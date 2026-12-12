/*
 * FileOps.cpp
 *
 * Implementation of the FileOps class for thread-safe file operations.
 *
 * MIT License
 *
 * Copyright (c) 2025 Nouku Technologies
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "FileOps.hpp"
#include "Clock.hpp"
#include "SafeFile.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>
#include <memory>
#include <functional>

using namespace logger;

// Necessary constants and static variables
static constexpr std::string_view nullString = "";
static constexpr std::string_view DEFAULT_FILE_EXTN = ".txt";

/*static*/ bool FileOps::isFileEmpty(const std::filesystem::path& file) noexcept
{
    if (fileExists(file))
    {
        std::ifstream fileStream(file, std::ios::binary);
        if (fileStream.is_open())
            return fileStream.peek() == std::ifstream::traits_type::eof();
    }
    return false;
}

/*static*/ bool FileOps::fileExists(const std::filesystem::path& file) noexcept
{
    if (file.empty())
        return false;

    return std::filesystem::exists(file);
}

/*static*/ bool FileOps::removeFile(const std::filesystem::path& file) noexcept
{
    if (fileExists(file))
        return std::filesystem::remove(file);
    else
        return false;
}

/*static*/ bool FileOps::clearFile(const std::filesystem::path& file) noexcept
{
    if (fileExists(file))
    {
        return detail::writeLogFile(file, detail::OpenMode::Truncate, {}) == detail::OpenResult::Ok;
    }
    return false;
}

/*static*/ bool FileOps::createFile(const std::filesystem::path& file) noexcept
{
    if (file.empty() || fileExists(file))
        return false;
    
    return detail::writeLogFile(file, detail::OpenMode::CreateOnly, {}) == detail::OpenResult::Ok;
}

/*static*/ bool FileOps::readFileByteRange(FileOps& file,
                                    const std::streampos start,
                                    const std::streampos end,
                                    std::vector<char>& outBuff)
{
    try
    {
        if (file.isEmpty())
            throw std::runtime_error("File " + file.getFilePathObj().string() + " empty to read");

        std::streampos fileSize = file.getFileSize();
        if (start > fileSize || end > fileSize || start > end)
        {
            if (start > fileSize)
                throw std::runtime_error("Out of bound: Start pos is greater than file size");
            else if (end > fileSize)
                throw std::runtime_error("Out of bound: End pos is greater than file size");
            else
                throw std::runtime_error("Out of bound: Start pos is greater than end pos");
        }

        std::ifstream ifile(file.getFilePathObj(), std::ios::binary);
        if (!ifile)
            throw std::runtime_error("File " + file.getFilePathObj().string() + " can't be opened for reading");

        auto bytesToRead = end - start;
        outBuff.clear();
        outBuff.resize(bytesToRead);
        ifile.seekg(start, std::ios::beg);
        ifile.read(outBuff.data(), bytesToRead);

        if (!ifile)
            throw std::runtime_error("File " + file.getFilePathObj().string() + " can't be read even after opening");

        return true;
    }
    catch(...)
    {
        auto excpPtr = std::current_exception();
        try { file.addRaisedException(excpPtr); } catch (...) {}   // best effort; keep noexcept
    }
    return false;
}

/*static*/bool FileOps::readFileLineRange(FileOps& file,
                                        const size_t startLineNo,
                                        const size_t endLineNo,
                                        std::vector<std::string>& outBuf)
{
    try
    {
        if (file.isEmpty())
            throw std::runtime_error("File " + file.getFilePathObj().string() + " empty to read");

        if (startLineNo > endLineNo)
            throw std::runtime_error("Out of bound: Start pos is greater than end pos");

        std::ifstream ifile(file.getFilePathObj(), std::ios::binary);
        if (!ifile)
            throw std::runtime_error("File " + file.getFilePathObj().string() + " can't be opened for reading");

        outBuf.clear();
        std::string readLine;
        size_t readLineCnt = 0;
        while (std::getline(ifile, readLine))
        {
            ++readLineCnt;
            if (readLineCnt >= startLineNo)
            {
                if (readLineCnt <= endLineNo)
                    outBuf.emplace_back(readLine);
            }
            readLine.clear();
            if (readLineCnt > endLineNo)
                break;
        }
        if (!ifile)
            throw std::runtime_error("File " + file.getFilePathObj().string() + " can't be read even after opening");

        return true;
    }
    catch(...)
    {
        auto excpPtr = std::current_exception();
        try { file.addRaisedException(excpPtr); } catch (...) {}   // best effort; keep noexcept
    }
    return false;
}

void FileOps::populateFilePathObj(const StdTupple& fileDetails)
{
    //First of all let us wait for any ongoing file operations (if any) to finish
    std::unique_lock<std::mutex> lock(m_FileOpsMutex);


    if (!std::get<0>(fileDetails).empty())
        m_FileName = std::get<0>(fileDetails);

    if (!std::get<1>(fileDetails).empty())
        m_FilePath = std::get<1>(fileDetails);

    if (!std::get<2>(fileDetails).empty())
        m_FileExtension = std::get<2>(fileDetails);

    if (!m_FileName.empty())
    {
        if (m_FileExtension.empty())
        {
            if (m_FileName.find('.') != std::string::npos)
            {
                m_FileExtension = m_FileName.substr(m_FileName.find_last_of('.'));
            }
            else
            {
                m_FileExtension = DEFAULT_FILE_EXTN;
                m_FileName += m_FileExtension;
            }
        }
        else
        {
            m_FileName = m_FileName.substr(0, m_FileName.find_last_of('.')); //It is expected that the file name will have only one extension
            m_FileName += m_FileExtension;
        }
        
        auto getSeparator = []()
        {
            #ifdef _WIN32
                return "\\";
            #elif __linux__ || __APPLE__ || __FreeBSD__ || __OpenBSD__ || __NetBSD__ || __MACH__
                return "/";
            #endif
        };

        if (m_FilePath.empty())
        {
#if defined(_WIN32)
            auto pathSeparator = m_FileName.find_last_of("/\\");   // Windows accepts both separators
#else
            auto pathSeparator = m_FileName.find_last_of('/');      // '\\' is a valid file-name character on POSIX
#endif

            if (pathSeparator != std::string::npos)
            {
                //Separate the file name and path from the incoming string
                m_FilePath = m_FileName.substr(0, pathSeparator + 1);
                m_FileName = m_FileName.substr(pathSeparator + 1);
            }
            else    //If the file name does not contain any path, then use the current path
            {
                m_FilePath = std::filesystem::current_path().string();
                m_FilePath += getSeparator();
            }
        }
        else //If the file path doesn't end with a separator, then add it
        {
#if defined(_WIN32)
            if (m_FilePath.back() != '/' && m_FilePath.back() != '\\')
#else
            if (m_FilePath.back() != '/')   // a trailing '\\' is part of the directory name on POSIX
#endif
            {
                m_FilePath += getSeparator();
            }
        }
        //Finally create the file path object
        m_FilePathObj = std::filesystem::path(m_FilePath + m_FileName);
    }
    //All done, now we can set the flag to false
    //and notify any waiting threads
}

FileOps::FileOps(const std::uintmax_t maxFileSize,
                 const std::string_view fileName, 
                 const std::string_view filePath, 
                 const std::string_view fileExtension)
    : LoggingOps()
    , m_FileName(fileName)
    , m_FilePath(filePath)
    , m_FileExtension(fileExtension)
    , m_FileContent(DataQ())
    , m_MaxFileSize(maxFileSize)
{
    auto fileDetails = std::make_tuple(m_FileName, m_FilePath, m_FileExtension);
    // Initialize the file path object
    populateFilePathObj(fileDetails);
    //Spawn a thread to keep watch and pull the data from the data records queue
    //and write it to the file whenever it is available
    std::function<void()> watcherThread = [this]() { keepWatchAndPull(); };
    m_watcher = std::thread(std::move(watcherThread));
}

FileOps::~FileOps()
{
    stopWatcher();
}

FileOps& FileOps::setFileName(const std::string_view fileName)
{
    if (fileName.empty() || fileName == m_FileName)
        return *this;

    populateFilePathObj(std::make_tuple(std::string(fileName), nullString.data(), nullString.data()));
    return *this;   // Builder pattern
}

FileOps& FileOps::setFilePath(const std::string_view filePath)
{
    if (filePath.empty() || filePath == m_FilePath)
        return *this;

    populateFilePathObj(std::make_tuple(nullString.data(), std::string(filePath), nullString.data()));
    return *this;
}

FileOps& FileOps::setFileExtension(const std::string_view fileExtension)
{
    if (fileExtension.empty() || fileExtension == m_FileExtension)
        return *this;

    populateFilePathObj(std::make_tuple(nullString.data(), nullString.data(), std::string(fileExtension)));
    return *this;
}

std::uintmax_t FileOps::getFileSize()
{
    std::uintmax_t fileSize = 0;
    if (fileExists())
    {
        flush();
        std::scoped_lock<std::mutex> fileLock(m_FileOpsMutex);
        std::error_code ec;
        fileSize = std::filesystem::file_size(m_FilePathObj, ec);
        if (ec)
        {
            std::ostringstream os;
            os << "Exception occured while reading file size-->";
            os << "Thread[" << std::this_thread::get_id() << "], ";
            os << "Excp Msg: " << ec.message() << std::endl;
            throw std::runtime_error(os.str());
        }
    }
    return fileSize;
}

bool FileOps::createFile()
{
    auto retVal = false;
    {
        std::unique_lock<std::mutex> fileLock(m_FileOpsMutex);
        // Check and create under the lock; append mode never truncates a file another thread just created
        if (!fileExists())
        {
            retVal = detail::writeLogFile(m_FilePathObj, detail::OpenMode::CreateOnly, {}) == detail::OpenResult::Ok;
        }
    }
    return retVal;
}

bool FileOps::deleteFile()
{
    auto retVal = false;
    if (fileExists())
    {
        std::unique_lock<std::mutex> fileLock(m_FileOpsMutex);
        std::error_code ec;   // non-throwing overload: failure is reported via the return value
        retVal = std::filesystem::remove(m_FilePathObj, ec);
        fileLock.unlock();
    }
    return retVal;
}

bool FileOps::renameFile(const std::string_view newFileName)
{
    if (newFileName.empty())
        return false;

    auto success = false;

    if (fileExists() && newFileName != m_FileName)
    {
        std::unique_lock<std::mutex> lock(m_FileOpsMutex);

        std::filesystem::path newPath = m_FilePathObj.parent_path() / newFileName;
        // error_code overload: failure is reported via the return value instead of throwing
        std::error_code ec;
        std::filesystem::rename(m_FilePathObj, newPath, ec);
        lock.unlock();
        success = !ec;
    }
    return success;
}

void FileOps::readFile()
{
    if (m_FilePathObj.empty())
        throw std::runtime_error("File path is empty");

    // Check if there is any data in the data records queue
    // and wait for it to be processed before reading the file
    flush();

    std::unique_lock<std::mutex> fileLock(m_FileOpsMutex);
    DataQ().swap(m_FileContent); // Clear under the lock: a concurrent readFile()/getFileContent() must not see it half-filled

    if (std::filesystem::exists(m_FilePathObj))
    {
        std::ifstream file(m_FilePathObj, std::ios::binary);
        if (file.is_open())
        {
            std::string line;
            while (std::getline(file, line))
            {
                m_FileContent.emplace(line);
                line.clear();
            }
        }
        else
        {
            fileLock.unlock();
            throw std::runtime_error("Failed to open file: " + m_FilePathObj.string());
        }
    }
    fileLock.unlock();
}

bool FileOps::clearFile()
{
    auto retVal = false;
    std::unique_lock<std::mutex> fileLock(m_FileOpsMutex);

    if (fileExists())
    {
        retVal = detail::writeLogFile(m_FilePathObj, detail::OpenMode::Truncate, {}) == detail::OpenResult::Ok;
    }
    fileLock.unlock();
    return retVal;
}

void FileOps::writeDataTo(const std::string_view data)
{
    try
    {
        if (data.empty())
            return;

        // Existence check, size check, rotation and enqueue are one step per sink; otherwise
        // writers racing on a missing/just-rotated file enqueue without the size check
        std::scoped_lock<std::mutex> rotateLock(m_rotateMtx);
        if (!fileExists())
        {
            // Another writer may have created it first; that is fine
            if (createFile() || fileExists())
                push(data);
            else
                throw std::runtime_error("File neither exists nor can be created");
        }
        else
        {
            /**
             * First check if the current log file
             * size and the data size to be written
             * exceeds the max file size limit set
             * by the user. If so then rename the
             * existing file with the current time
             * stamp and create a new blank file
             * for further logging/writting. Throw
             * exception for any runtime error case.
             */
            flush(); //Flush the data whatever in the queue waiting to be written
            // Now get the file size
            auto currFileSize = getFileSize();
            // Each 4096-byte chunk is written as its own line, so count one terminator per chunk
            const auto chunks = (data.size() + bufferSize - 2) / (bufferSize - 1);
            if ((currFileSize + data.size() + chunks) > m_MaxFileSize)   // an exact fit stays in the current file
            {
                Clock clock;
                auto currentTimeStr = clock.getLocalTimeStr("%d%m%Y_%H%M%S");
                auto currentFileName = getFileName();
                auto currentFileExtension = getFileExtension();
                // Strip only the trailing extension: find() would stop at the first ".log" of a name like app.log.worker.log
                const auto stem = currentFileName.substr(0, currentFileName.size() - currentFileExtension.size());
                const auto archivePrefix = stem + "_";
                const auto baseName = archivePrefix + currentTimeStr;
                // With a retention cap the archives live in their own directory (<name>.archive next to the log),
                // so pruning can never reach another sink's files; uncapped keeps them beside the log as before.
                const std::size_t keep = m_MaxArchives;   // one snapshot for this rotation
                const auto logDir = m_FilePathObj.parent_path();
                const auto archiveDir = keep > 0 ? logDir / (stem + ".archive") : logDir;
                if (keep > 0)
                {
                    std::error_code dirEc;
                    std::filesystem::create_directory(archiveDir, dirEc);
                    // Must be a real directory: a planted symlink or file of that name is refused
                    if (std::filesystem::symlink_status(archiveDir, dirEc).type() != std::filesystem::file_type::directory)
                        throw std::runtime_error("Archive directory is missing or not a directory: " + archiveDir.string());
                }
                auto newFileName = nextArchiveName(archiveDir, archivePrefix, baseName, currentFileExtension);
                if (renameFile(keep > 0 ? (std::filesystem::path(stem + ".archive") / newFileName).string() : newFileName))
                {
                    setFileName(currentFileName);
                    createFile();
                    pruneArchives(keep, archiveDir, archivePrefix, currentFileExtension);
                }
                else
                {
                    throw std::runtime_error("File limit exceeds but can not be renamed");
                }
            }
            push(data);
        }
    }
    catch(...)
    {
        try { addRaisedException(std::current_exception()); } catch (...) {}   // best effort
    }
}

// Rotation order of an archive name `<prefix><DDMMYYYY>_<HHMMSS>[_<n>]<extension>`: the timestamp as
// YYYYMMDDHHMMSS, then the suffix (none = 0). nullopt if the name is not exactly such a name. Order comes
// from the name, not the file's modification time, so it survives coarse clocks, copies and restarts.
static std::optional<std::pair<std::uint64_t, std::uint64_t>>
archiveOrder(const std::string& name, const std::string& prefix, const std::string& extension)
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
    return std::make_pair(stamp, suffix);
}

std::string FileOps::nextArchiveName(const std::filesystem::path& archiveDir, const std::string& archivePrefix, const std::string& baseName, const std::string& extension) const
{
    const auto plain = baseName + extension;
    const auto wanted = archiveOrder(plain, archivePrefix, extension);
    if (!wanted)
        return plain;   // not reachable for a name built from Clock's format; keep the plain name rather than throw
    // Highest suffix already used in this second (plain name = 0). "Highest + 1" rather than "first free" keeps
    // rotation order equal to name order even after the older archives of that second were pruned.
    std::optional<std::uint64_t> highest;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(archiveDir, ec), end; !ec && it != end; it.increment(ec))
    {
        const auto order = archiveOrder(it->path().filename().string(), archivePrefix, extension);
        if (order && order->first == wanted->first)
            highest = std::max(highest.value_or(0), order->second);
    }
    std::string chosen = plain;
    if (ec)
    {
        // The directory cannot be listed (e.g. write+search but no read permission): probe candidate names
        // directly, first free one wins, as before pruning existed. Pruning cannot list either, so order
        // does not matter here, and no existing archive can be replaced.
        for (std::uint64_t n = 1; std::filesystem::exists(std::filesystem::symlink_status(archiveDir / chosen, ec)); ++n)
            chosen = baseName + "_" + std::to_string(n) + extension;
        return chosen;
    }
    if (highest)
    {
        if (*highest >= 999999999999999999ULL)
            throw std::runtime_error("Archive suffix limit reached for " + plain);
        chosen = baseName + "_" + std::to_string(*highest + 1) + extension;
    }
    if (std::filesystem::exists(std::filesystem::symlink_status(archiveDir / chosen, ec)))
        throw std::runtime_error("Rotated file name already exists: " + chosen);
    return chosen;
}

void FileOps::pruneArchives(const std::size_t keep, const std::filesystem::path& archiveDir,
                            const std::string& archivePrefix, const std::string& extension)
{
    if (keep == 0)
        return;
    std::error_code ec;
    std::vector<std::pair<std::pair<std::uint64_t, std::uint64_t>, std::filesystem::path>> archives;
    for (std::filesystem::directory_iterator it(archiveDir, ec), end; !ec && it != end; it.increment(ec))
    {
        const auto order = archiveOrder(it->path().filename().string(), archivePrefix, extension);
        if (!order)
            continue;
        // symlink_status: a planted symlink is an entry like any other and is removed itself, never followed
        std::error_code typeEc;
        const auto type = it->symlink_status(typeEc).type();
        if (typeEc || (type != std::filesystem::file_type::regular && type != std::filesystem::file_type::symlink))
            continue;
        archives.emplace_back(*order, it->path());
    }
    if (ec)
    {
        addRaisedException(std::make_exception_ptr(std::runtime_error("Archive pruning could not list " + archiveDir.string())));
        return;
    }
    if (archives.size() <= keep)
        return;
    std::sort(archives.begin(), archives.end());   // oldest first
    for (std::size_t i = 0; i < archives.size() - keep; ++i)
    {
        std::error_code rmEc;
        std::filesystem::remove(archives[i].second, rmEc);
        if (rmEc)
            addRaisedException(std::make_exception_ptr(std::runtime_error("Archive pruning could not delete " + archives[i].second.string())));
    }
}

void FileOps::writeToOutStreamObject(BufferQ&& dataQueue, std::exception_ptr& excpPtr)
{
    if (dataQueue.empty())
        return;

    try
    {
        std::string errMsg;
        std::unique_lock<std::mutex> fileLock(m_FileOpsMutex);

        // Build the batch, then write it with one open/write/close that refuses a symlink (LOG-01)
        std::string batch;
        while (!dataQueue.empty())
        {
            batch += dataQueue.front().c_str();   // a chunk ends at its first NUL, as before
            batch += '\n';
            dataQueue.pop();
        }
        const auto result = detail::writeLogFile(m_FilePathObj, detail::OpenMode::Append, batch);
        if (result == detail::OpenResult::OpenFailed)
        {
            std::ostringstream osstr;
            osstr << "WRITING_ERROR : [";
            osstr << std::this_thread::get_id();
            osstr << "]: File [" << m_FilePathObj.string();
            osstr << "] can not be opened to write log data: " << "\n";
            errMsg = osstr.str();
        }
        else if (result == detail::OpenResult::WriteFailed)
        {
            // Opening can succeed while writing fails later (e.g. disk full); report it instead of dropping silently
            std::ostringstream osstr;
            osstr << "WRITING_ERROR : [" << std::this_thread::get_id() << "]: Failed writing log data to file ["
                  << m_FilePathObj.string() << "]\n";
            errMsg = osstr.str();
        }
        fileLock.unlock();

        if (!errMsg.empty())
            throw std::runtime_error(errMsg);
    }
    catch(...)
    {
        excpPtr = std::current_exception();
    }
}

bool FileOps::isEmpty()
{
    flush();
    std::unique_lock<std::mutex> fileLock(m_FileOpsMutex);
    std::ifstream file(m_FilePathObj.string(), std::ios::ate | std::ios::binary);
    if (!file)
    {
        fileLock.unlock();
        return false;
    }

    auto retVal = file.tellg();
    file.close();
    fileLock.unlock();
    return retVal == 0;
}

