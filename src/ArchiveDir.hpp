/*
 * Internal helpers (not installed) for rotated log files: a handle on the directory that holds them,
 * name parsing, collision-free naming and oldest-first pruning.
 *
 * With a retention cap the directory is opened once without following a symlink (POSIX: O_NOFOLLOW |
 * O_DIRECTORY) and every later step (listing, moving the log in, deleting) goes through that
 * descriptor, so swapping the path for a symlink after the open cannot redirect them. On Windows, and
 * for the uncapped layout, plain path operations are used.
 */
#ifndef LOGGER_ARCHIVE_DIR_HPP
#define LOGGER_ARCHIVE_DIR_HPP

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace logger::detail
{
    class ArchiveDir
    {
        public:
            /// Handle that uses plain path operations (the uncapped layout: archives beside the log file).
            explicit ArchiveDir(std::filesystem::path dir) : m_path(std::move(dir)) {}

            /**
             * Create (if missing) and open `dir` without following a symlink at the last component.
             * nullopt plus a message in `error` if it is a symlink, not a directory, or cannot be opened.
             */
            static std::optional<ArchiveDir> openPinned(const std::filesystem::path& dir, std::string& error)
            {
                std::error_code ec;
#ifndef _WIN32
                // The owning object exists before the descriptor does, so nothing that can throw (the path copy,
                // the error strings) runs while a descriptor is held without an owner.
                ArchiveDir handle(dir);
                (void)::mkdir(dir.c_str(), 0750);   // an existing directory is fine; anything else is caught below
                handle.m_fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
                if (handle.m_fd < 0)
                {
                    error = "Archive directory is missing, not a directory or a symlink: " + dir.string();
                    return std::nullopt;
                }
                // Refuse a directory someone else owns or that others can write to: they could add or swap entries
                struct stat st{};
                if (::fstat(handle.m_fd, &st) != 0 || st.st_uid != ::geteuid() || (st.st_mode & (S_IWGRP | S_IWOTH)) != 0)
                {
                    error = "Archive directory is not owned by this user or is writable by others: " + dir.string();
                    return std::nullopt;   // handle closes the descriptor
                }
                return handle;
#else
                std::filesystem::create_directory(dir, ec);
                if (std::filesystem::symlink_status(dir, ec).type() != std::filesystem::file_type::directory)
                {
                    error = "Archive directory is missing, not a directory or a symlink: " + dir.string();
                    return std::nullopt;
                }
                return ArchiveDir(dir);
#endif
            }

            ArchiveDir(const ArchiveDir&) = delete;
            ArchiveDir& operator=(const ArchiveDir&) = delete;
            ArchiveDir(ArchiveDir&& other) noexcept : m_path(std::move(other.m_path)), m_fd(other.m_fd) { other.m_fd = -1; }
            ArchiveDir& operator=(ArchiveDir&& other) noexcept
            {
                if (this != &other)
                {
                    closeFd();
                    m_path = std::move(other.m_path);
                    m_fd = other.m_fd;
                    other.m_fd = -1;
                }
                return *this;
            }
            ~ArchiveDir() { closeFd(); }

            /// True when operations go through a pinned descriptor rather than the path.
            bool pinned() const noexcept { return m_fd >= 0; }
            const std::filesystem::path& path() const noexcept { return m_path; }

            /// Entry names in the directory. `ec` is set (and the result partial) if it cannot be read.
            std::vector<std::string> names(std::error_code& ec) const
            {
                std::vector<std::string> out;
                ec.clear();
#ifndef _WIN32
                if (m_fd >= 0)
                {
                    // Close-on-exec duplicate in one step (plain dup() would clear the flag), owned by the stream
                    // as soon as fdopendir succeeds, so an exception while collecting names cannot leak it.
                    const int copy = ::fcntl(m_fd, F_DUPFD_CLOEXEC, 0);
                    if (copy < 0)
                    {
                        ec = std::error_code(errno, std::generic_category());
                        return out;
                    }
                    std::unique_ptr<DIR, int (*)(DIR*)> dir(::fdopendir(copy), &::closedir);   // closing it closes the duplicate
                    if (!dir)
                    {
                        const int err = errno;
                        ::close(copy);
                        ec = std::error_code(err, std::generic_category());
                        return out;
                    }
                    ::rewinddir(dir.get());
                    errno = 0;
                    // readdir is only unsafe when one stream is shared between threads; this stream is local to the call
                    while (const dirent* entry = ::readdir(dir.get()))   // NOLINT(concurrency-mt-unsafe)
                    {
                        const std::string name = entry->d_name;
                        if (name != "." && name != "..")
                            out.push_back(name);
                    }
                    if (errno != 0)
                        ec = std::error_code(errno, std::generic_category());
                    return out;
                }
#endif
                for (std::filesystem::directory_iterator it(m_path, ec), end; !ec && it != end; it.increment(ec))
                    out.push_back(it->path().filename().string());
                return out;
            }

            /// True if an entry of this name exists (a symlink counts, it is not followed).
            bool exists(const std::string& name) const
            {
                return type(name) != std::filesystem::file_type::not_found;
            }

            /// Type of the entry itself (never of a symlink's target); not_found if absent.
            std::filesystem::file_type type(const std::string& name) const
            {
#ifndef _WIN32
                if (m_fd >= 0)
                {
                    struct stat st{};
                    if (::fstatat(m_fd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0)
                        return std::filesystem::file_type::not_found;
                    if (S_ISREG(st.st_mode)) return std::filesystem::file_type::regular;
                    if (S_ISLNK(st.st_mode)) return std::filesystem::file_type::symlink;
                    if (S_ISDIR(st.st_mode)) return std::filesystem::file_type::directory;
                    return std::filesystem::file_type::unknown;
                }
#endif
                std::error_code ec;
                const auto status = std::filesystem::symlink_status(m_path / name, ec);
                return ec ? std::filesystem::file_type::not_found : status.type();
            }

            /// Delete the entry itself (a symlink is removed, never followed). False on failure.
            bool remove(const std::string& name) const
            {
#ifndef _WIN32
                if (m_fd >= 0)
                    return ::unlinkat(m_fd, name.c_str(), 0) == 0;
#endif
                std::error_code ec;
                std::filesystem::remove(m_path / name, ec);
                return !ec;
            }

            /// Move `from` into this directory as `newName`. The caller has checked the name is free.
            bool moveIn(const std::filesystem::path& from, const std::string& newName) const
            {
#ifndef _WIN32
                if (m_fd >= 0)
                    return ::renameat(AT_FDCWD, from.c_str(), m_fd, newName.c_str()) == 0;
#endif
                std::error_code ec;
                std::filesystem::rename(from, m_path / newName, ec);
                return !ec;
            }

        private:
            void closeFd() noexcept
            {
#ifndef _WIN32
                if (m_fd >= 0)
                    ::close(m_fd);
#endif
                m_fd = -1;
            }

            std::filesystem::path m_path;
            int m_fd = -1;
    };

    using ArchiveOrder = std::pair<std::uint64_t, std::uint64_t>;

    /**
     * Rotation order of a name `<prefix><DDMMYYYY>_<HHMMSS>[_<n>]<extension>`: the timestamp as
     * YYYYMMDDHHMMSS, then the suffix (none = 0). nullopt if the name is not exactly such a name. The
     * order comes from the name, not the modification time, so it survives coarse clocks, copies and restarts.
     */
    inline std::optional<ArchiveOrder> archiveOrder(const std::string& name, const std::string& prefix, const std::string& extension)
    {
        if (name.size() < prefix.size() + 15 + extension.size() || name.compare(0, prefix.size(), prefix) != 0)
            return std::nullopt;
        if (name.compare(name.size() - extension.size(), extension.size(), extension) != 0)
            return std::nullopt;
        const auto body = name.substr(prefix.size(), name.size() - prefix.size() - extension.size());
        const auto allDigits = [&](const std::size_t from, const std::size_t count)
        {
            if (from + count > body.size())
                return false;
            for (std::size_t i = from; i < from + count; ++i)
                if (body[i] < '0' || body[i] > '9')
                    return false;
            return true;
        };
        if (!allDigits(0, 8) || body.size() < 15 || body[8] != '_' || !allDigits(9, 6))
            return std::nullopt;
        std::uint64_t suffix = 0;
        if (body.size() > 15)
        {
            // `_<n>`: 1 to 18 digits (fits uint64_t; nextArchiveName refuses to go past that)
            if (body[15] != '_' || body.size() < 17 || body.size() > 34 || !allDigits(16, body.size() - 16))
                return std::nullopt;
            suffix = std::stoull(body.substr(16));
        }
        const auto num = [&](const std::size_t from, const std::size_t count) { return std::stoull(body.substr(from, count)); };
        const std::uint64_t stamp = num(4, 4) * 10000000000ULL + num(2, 2) * 100000000ULL + num(0, 2) * 1000000ULL + num(9, 6);
        return ArchiveOrder{stamp, suffix};
    }

    /**
     * Name for the next archive of the second encoded in `baseName` (`<prefix><DDMMYYYY>_<HHMMSS>`): the
     * plain name if free, otherwise a suffix above every one already used in that second ("highest + 1"
     * rather than "first free", so rotation order equals name order even after older ones were pruned).
     * `scan` is for the capped layout; the uncapped layout just probes for a free name, which does not
     * grow with the number of archives. Throws if no safe name can be chosen.
     */
    inline std::string nextArchiveName(const ArchiveDir& dir, const std::string& prefix, const std::string& baseName,
                                       const std::string& extension, const bool scan)
    {
        const auto plain = baseName + extension;
        const auto wanted = archiveOrder(plain, prefix, extension);
        std::optional<std::uint64_t> highest;
        bool scanned = false;
        if (scan && wanted)
        {
            std::error_code ec;
            for (const auto& name : dir.names(ec))
            {
                const auto order = archiveOrder(name, prefix, extension);
                if (order && order->first == wanted->first)
                    highest = std::max(highest.value_or(0), order->second);
            }
            scanned = !ec;   // an incomplete scan must not be trusted; fall back to probing
        }
        std::string chosen = plain;
        if (scanned)
        {
            if (highest)
            {
                if (*highest >= 999999999999999999ULL)
                    throw std::runtime_error("Archive suffix limit reached for " + plain);
                chosen = baseName + "_" + std::to_string(*highest + 1) + extension;
            }
        }
        else
        {
            for (std::uint64_t n = 1; dir.exists(chosen); ++n)
                chosen = baseName + "_" + std::to_string(n) + extension;
        }
        if (dir.exists(chosen))
            throw std::runtime_error("Rotated file name already exists: " + chosen);
        return chosen;
    }

    /**
     * Delete the oldest archives beyond `keep` (0 = keep all). Only regular files and symlinks named
     * exactly like a rotation result are considered; a symlink is removed, never followed. Returns a message
     * per failure; the caller decides how to report them.
     */
    inline std::vector<std::string> pruneArchives(const ArchiveDir& dir, const std::size_t keep,
                                                   const std::string& prefix, const std::string& extension)
    {
        std::vector<std::string> problems;
        if (keep == 0)
            return problems;
        std::error_code ec;
        std::vector<std::pair<ArchiveOrder, std::string>> archives;
        for (const auto& name : dir.names(ec))
        {
            const auto order = archiveOrder(name, prefix, extension);
            if (!order)
                continue;
            const auto type = dir.type(name);
            if (type == std::filesystem::file_type::regular || type == std::filesystem::file_type::symlink)
                archives.emplace_back(*order, name);
        }
        if (ec)
        {
            problems.push_back("Archive pruning could not list " + dir.path().string());
            return problems;
        }
        if (archives.size() <= keep)
            return problems;
        std::sort(archives.begin(), archives.end());   // oldest first
        for (std::size_t i = 0; i < archives.size() - keep; ++i)
            if (!dir.remove(archives[i].second))
                problems.push_back("Archive pruning could not delete " + (dir.path() / archives[i].second).string());
        return problems;
    }
}

#endif // LOGGER_ARCHIVE_DIR_HPP
