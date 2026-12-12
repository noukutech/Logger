/*
 * Internal helpers (not installed): open log files without following a symlink at the final
 * path component, accept only regular files, and create them with mode 0640 (LOG-01, NEW-2).
 * Limits: a symlinked parent directory is still followed and a hard link to another file is not
 * detected, so this does not stop a user who controls the log directory from every redirect.
 *
 * POSIX only. On Windows (MinGW) these fall back to std::ofstream with no symlink protection.
 */
#ifndef LOGGER_SAFE_FILE_HPP
#define LOGGER_SAFE_FILE_HPP

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string_view>

#ifndef _WIN32
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

namespace logger::detail
{
    enum class OpenResult { Ok, OpenFailed, WriteFailed };

    enum class OpenMode
    {
        Append,         ///< create if missing, append
        CreateOnly,     ///< create if missing, write nothing
        Truncate        ///< truncate an existing file, never create
    };

#ifndef _WIN32
    /**
     * Opens `path` for writing: no symlink at the last component (O_NOFOLLOW), regular files only,
     * close-on-exec, mode 0640 for new files. O_NONBLOCK keeps a FIFO from hanging the open; the
     * fstat check then rejects it. Truncation happens only after that check. Returns -1 on failure.
     */
    inline int openLogFd(const std::filesystem::path& path, const OpenMode mode) noexcept
    {
        int flags = O_WRONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
        if (mode != OpenMode::Truncate)
            flags |= O_APPEND | O_CREAT;
        const int fd = ::open(path.c_str(), flags, 0640);
        if (fd < 0)
            return -1;
        // With O_APPEND the kernel moves to the end on every write anyway; seeking there first makes
        // RLIMIT_FSIZE apply on platforms that skip the check for a fresh O_APPEND descriptor (macOS).
        if (mode != OpenMode::Truncate)
            (void)::lseek(fd, 0, SEEK_END);
        struct stat st{};
        if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || (mode == OpenMode::Truncate && ::ftruncate(fd, 0) != 0))
        {
            ::close(fd);
            return -1;
        }
        return fd;
    }
#endif

    /**
     * Applies `mode` to `path` and writes `data` (empty for CreateOnly/Truncate). A refused open
     * (symlink, directory, FIFO, missing parent, permission) is OpenFailed; a failed or short
     * write is WriteFailed.
     */
    inline OpenResult writeLogFile(const std::filesystem::path& path, const OpenMode mode, const std::string_view data) noexcept
    {
#ifndef _WIN32
        const int fd = openLogFd(path, mode);
        if (fd < 0)
            return OpenResult::OpenFailed;
        OpenResult result = OpenResult::Ok;
        const char* p = data.data();
        std::size_t left = data.size();
        while (left > 0)
        {
            const ssize_t n = ::write(fd, p, left);
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                result = OpenResult::WriteFailed;
                break;
            }
            p += n;
            left -= static_cast<std::size_t>(n);
        }
        if (::close(fd) != 0 && result == OpenResult::Ok)
            result = OpenResult::WriteFailed;
        return result;
#else
        try
        {
            std::ios::openmode m = std::ios::out | std::ios::binary;
            m |= (mode == OpenMode::Truncate) ? std::ios::trunc : std::ios::app;
            std::ofstream file(path, m);
            if (!file.is_open())
                return OpenResult::OpenFailed;
            file.write(data.data(), static_cast<std::streamsize>(data.size()));
            file.close();
            return file.fail() ? OpenResult::WriteFailed : OpenResult::Ok;
        }
        catch (...)
        {
            return OpenResult::OpenFailed;
        }
#endif
    }
}

#endif // LOGGER_SAFE_FILE_HPP
