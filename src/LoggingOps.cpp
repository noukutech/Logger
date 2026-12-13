/*
 * MIT License
 * 
 * Copyright (c) 2024 Nouku Technologies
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
 * 
 * File: LoggingOps.cpp
 * Description: Implementation of the LoggingOps class for asynchronous data operations.
 * See LoggingOps.hpp for class definition and documentation.
 */

#include "LoggingOps.hpp"
#include "Logger.hpp"
#include "SafeFile.hpp"
#include "Clock.hpp"

#include <sstream>
#include <bitset>
#include <filesystem>
#include <fstream>
#include <stdexcept>

using namespace logger;

static std::mutex m_excpFileMtx;

namespace logger
{
/*friend*/ void operator<<(LoggingOps& obj, const std::ostringstream& oss)
{
    if (oss.good())
        obj.write(oss.str());
}

/*friend*/ void operator<<(LoggingOps& obj, const std::istringstream& iss)
{
    if (iss.good())
        obj.write(iss.str());
}

/*friend*/ void operator<<(LoggingOps& obj, const std::string_view data)
{
    if (!data.empty())
        obj.write(data);
}

/*friend*/ void operator<<(LoggingOps& obj, const std::vector<std::string>& dataVec)
{
    if (!dataVec.empty())
        obj.write(dataVec);
}

/*friend*/ void operator<<(LoggingOps& obj, const std::list<std::string>& dataList)
{
    if (!dataList.empty())
        obj.write(dataList);
}
}   // namespace logger

LoggingOps::LoggingOps()
    : m_DataRecords()
    , m_dataReady(false)
    , m_shutAndExit(false)
    , m_excpPtrVec(0)
{
}

/*virtual*/LoggingOps::~LoggingOps()
{
    // Derived classes stop the watcher in their own destructors (while their
    // overrides are still alive); this call is a no-op in that case.
    stopWatcher();

    collectAndPrintExceptions();
}

void LoggingOps::stopWatcher()
{
    {
        std::scoped_lock<std::mutex> dataLock(m_DataRecordsMtx);
        // Set flag true to indicate shutting down; the watcher drains pending records first
        m_shutAndExit = true;
    }
    m_DataRecordsCv.notify_all();

    if (m_watcher.joinable())
        m_watcher.join();
}

namespace
{
    // Split a record into chunks of at most bufferSize - 1 bytes, each stored in an exactly sized string.
    // `onPushed(bytes)` runs after each chunk is stored, so a throw on a later chunk leaves every
    // already-stored chunk accounted for (record count and queued bytes alike).
    template<typename OnPushed>
    void appendChunks(BufferQ& queue, const std::string_view data, OnPushed onPushed)
    {
        constexpr size_t chunkSize = bufferSize - 1;
        for (size_t pos = 0; pos < data.size(); pos += chunkSize)
        {
            const auto chunk = data.substr(pos, chunkSize);
            queue.emplace(chunk);
            onPushed(chunk.size());
        }
    }

    // The record to store under a length limit: `data` itself, a cut copy held in `storage`, or an empty view
    // when not even one whole UTF-8 character fits. `cut` tells the caller the limit applied.
    std::string_view capRecord(const std::string_view data, const std::size_t maxRecord, std::string& storage, bool& cut)
    {
        cut = false;
        if (maxRecord == 0 || data.size() <= maxRecord)
            return data;
        cut = true;
        constexpr std::string_view marker = "...[truncated]";
        // The marker is part of the limit; a limit shorter than the marker gets a plain cut
        const bool withMarker = maxRecord >= marker.size();
        std::size_t keep = withMarker ? maxRecord - marker.size() : maxRecord;
        // data.size() > maxRecord >= keep, so data[keep] exists; back off to the start of a UTF-8 sequence
        while (keep > 0 && (static_cast<unsigned char>(data[keep]) & 0xC0) == 0x80)
            --keep;
        storage.assign(data.substr(0, keep));
        if (withMarker)
            storage += marker;
        return storage;
    }
}

bool LoggingOps::writeRecordNow(const std::string_view record)
{
    if (record.empty())
        return true;
    std::string storage;
    bool cut = false;
    const auto capped = capRecord(record, m_maxRecordBytes.load(std::memory_order_relaxed), storage, cut);
    if (cut)
        ++(capped.empty() ? m_recordsDropped : m_recordsTruncated);
    if (capped.empty())
        return false;   // nothing fits under the record limit; it is counted as dropped
    BufferQ single;
    appendChunks(single, capped, [](std::size_t) {});
    std::exception_ptr excpPtr = nullptr;
    writeToOutStreamObject(std::move(single), excpPtr);
    if (excpPtr)
    {
        // Best effort: the result below must not depend on being able to store the error
        try { addRaisedException(excpPtr); } catch (...) {}
        return false;
    }
    return true;
}

void LoggingOps::push(const std::string_view data)
{
    if (data.empty())
        return;

    bool notifyWatcher = false;
    std::exception_ptr pushFailure = nullptr;
    {
        std::unique_lock<std::mutex> lock(m_DataRecordsMtx);
        // Admission is decided on every pass, including after a wake-up that freed space: shutdown closes it, so steady
        // producers cannot keep the watcher from exiting and a blocked producer cannot enqueue behind an exited watcher.
        // The limits are re-read each time, so a producer waiting under Block follows a later setQueueLimits()
        // (a raised bound, a switch to DropNewest, a smaller bound the record can no longer meet).
        for (;;)
        {
            if (m_shutAndExit)
            {
                addRaisedException(std::make_exception_ptr(std::runtime_error("Log record dropped: logging after shutdown")));
                return;
            }
            if (m_maxQueuedBytes == 0 || m_queuedBytes + data.size() <= m_maxQueuedBytes)
                break;
            // A record larger than the whole bound can never fit; waiting would never end, so it is dropped under either policy
            if (data.size() > m_maxQueuedBytes)
            {
                ++m_recordsDropped;
                return;
            }
            // The queue is full: make the watcher drain it (it is otherwise only woken at 256 records). Notify only on
            // the false->true change, or blocked producers would wake each other in a loop for as long as the writer stalls.
            const bool wakeWatcher = !m_dataReady.exchange(true);
            if (m_overflowPolicy == OverflowPolicy::DropNewest)
            {
                ++m_recordsDropped;
                lock.unlock();
                if (wakeWatcher)
                    m_DataRecordsCv.notify_all();
                return;
            }
            if (wakeWatcher)
                m_DataRecordsCv.notify_all();
            m_DataRecordsCv.wait(lock);
        }
        try
        {
            appendChunks(m_DataRecords, data, [this](std::size_t bytes) { ++m_pushedSeq; m_queuedBytes += bytes; });
        }
        catch (...)
        {
            // Chunks stored before the failure are accepted; still apply the wake-up rule below
            pushFailure = std::current_exception();
        }
        // Once the queue holds at least 256 records, wake the watcher to write them out
        if (m_DataRecords.size() >= 256)
        {
            m_dataReady = true;
            notifyWatcher = true;
        }
    }
    if (notifyWatcher)
        m_DataRecordsCv.notify_all();
    if (pushFailure)
        std::rethrow_exception(pushFailure);
}

bool LoggingOps::pop(BufferQ& data)
{
    // Caller holds m_DataRecordsMtx
    m_dataReady = false;
    if (m_DataRecords.empty())
        return false;

    BufferQ().swap(data);
    data.swap(m_DataRecords);
    m_queuedBytes = 0;
    return true;
}

void LoggingOps::keepWatchAndPull()
{
    BufferQ dataq;
    do
    {
        std::unique_lock<std::mutex> dataLock(m_DataRecordsMtx);
        m_DataRecordsCv.wait(dataLock, [this]{ return m_dataReady || m_shutAndExit.load(); });

        const bool shutdown = m_shutAndExit.load();
        const bool success = pop(dataq);
        const auto batchSize = dataq.size();
        dataLock.unlock();
        if (success)
            m_DataRecordsCv.notify_all();   // producers blocked on a full queue can continue while we write

        if (success)
        {
            // The batch was already swapped out of the shared queue and the lock released,
            // so producers are not blocked; no separate writer thread is needed.
            std::exception_ptr excpPtr = nullptr;
            writeToOutStreamObject(std::move(dataq), excpPtr);
            if (excpPtr)
            {
                // Best effort: the watcher must keep running and advance m_writtenSeq, or flush() would hang
                try { addRaisedException(excpPtr); } catch (...) {}
            }
        }

        dataLock.lock();
        if (success)
            m_writtenSeq += batchSize;
        // Admission is already closed; exit once every accepted record is written
        const bool done = shutdown && m_DataRecords.empty();
        if (done)
            m_watcherDone = true;
        dataLock.unlock();
        // Wake flush() waiters
        m_DataRecordsCv.notify_all();

        if (done)
            break;
    } while (true);
}

void LoggingOps::flush()
{
    std::unique_lock<std::mutex> dataLock(m_DataRecordsMtx);
    // Wait only for records queued before this call, so steady producers cannot starve us
    const auto target = m_pushedSeq;
    // Shutdown does not release us early: the watcher drains every accepted record before it exits
    while (m_writtenSeq < target && !m_watcherDone)
    {
        // Re-arm on every wake-up: the watcher clears m_dataReady when it pops a batch
        if (!m_DataRecords.empty())
        {
            m_dataReady = true;
            m_DataRecordsCv.notify_all();
        }
        m_DataRecordsCv.wait(dataLock);
    }
}

void LoggingOps::write(const std::string_view data)
{
    if (data.empty())
        return;

    std::string storage;
    bool cut = false;
    const auto capped = capRecord(data, m_maxRecordBytes.load(std::memory_order_relaxed), storage, cut);
    if (cut)
        ++(capped.empty() ? m_recordsDropped : m_recordsTruncated);
    if (!capped.empty())
        writeDataTo(capped);
}

void LoggingOps::setQueueLimits(const QueueLimits& limits)
{
    {
        std::scoped_lock<std::mutex> lock(m_DataRecordsMtx);
        // One critical section for all three fields, so concurrent setters leave one complete configuration
        m_maxQueuedBytes = limits.maxQueuedBytes;
        m_overflowPolicy = limits.policy;
        m_maxRecordBytes.store(limits.maxRecordBytes, std::memory_order_relaxed);
    }
    m_DataRecordsCv.notify_all();   // a producer blocked under the old bound re-evaluates
}

void LoggingOps::write(const std::vector<std::string_view>& dataVec) noexcept
{
    if (!dataVec.empty())
    {
        for (const auto& data : dataVec)
            write(data);
    }
}

void LoggingOps::write(const std::list<std::string_view>& dataList) noexcept
{
    if (!dataList.empty())
    {
        for (const auto& data : dataList)
            write(data);
    }
}

void LoggingOps::write(const std::vector<std::string>& dataVec) noexcept
{
    if (!dataVec.empty())
    {
        for (const auto& data : dataVec)
            write(data);
    }
}

void LoggingOps::write(const std::list<std::string>& dataList) noexcept
{
    if (!dataList.empty())
    {
        for (const auto& data : dataList)
            write(data);
    }
}

void LoggingOps::write(const uint8_t data)
{
    write(std::bitset<8>(data).to_string());
}

void LoggingOps::write(const uint16_t data)
{
    write(std::bitset<16>(data).to_string());
}

void LoggingOps::write(const uint32_t data)
{
    write(std::bitset<32>(data).to_string());
}

void LoggingOps::write(const uint64_t data)
{
    write(std::bitset<64>(data).to_string());
}

void LoggingOps::append(const std::string_view data)
{
    write(data);
}

void LoggingOps::append(const uint8_t data)
{
    write(std::bitset<8>(data).to_string());
}

void LoggingOps::append(const uint16_t data)
{
    write(std::bitset<16>(data).to_string());
}

void LoggingOps::append(const uint32_t data)
{
    write(std::bitset<32>(data).to_string());
}

void LoggingOps::append(const uint64_t data)
{
    write(std::bitset<64>(data).to_string());
}

void LoggingOps::append(const std::vector<uint8_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::append(const std::vector<uint16_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::append(const std::vector<uint32_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::append(const std::vector<uint64_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::write(const std::vector<uint8_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::write(const std::vector<uint16_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::write(const std::vector<uint32_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::write(const std::vector<uint64_t>& binaryStream)
{
    if (!binaryStream.empty())
    {
        for (const auto& bindata : binaryStream)
            write(bindata);
    }
}

void LoggingOps::collectAndPrintExceptions()
{
    // Check for if there is any data write exceptions
    // before quitting. If so, log them in a common file
    if (m_excpPtrVec.empty() && m_recordsDropped.load() == 0)
        return;
    // Best-effort report, called from the destructor: nothing in here (formatting, allocation,
    // current_path, locking) may throw out of it, or the process terminates.
    try
    {
        auto constructMsg = [](const std::exception& excp)
        {
            std::stringstream ss;
            Clock clock("%Y%m%d_%H%M%S");
            ss << m_FieldSep << clock.getLocalTimeStr() << m_FieldSep;
            ss << std::this_thread::get_id() << m_FieldSep;
            ss << ">> " << Logger::escapeControlChars(excp.what()) << "\n";
            return ss.str();
        };

        auto currFilePath = std::filesystem::current_path().string();
        currFilePath += "/";
        //Finally create the file path object
        auto filePathObj = std::filesystem::path(currFilePath + m_ExcpLogFileName.data());

        std::unique_lock<std::mutex> fileLock(m_excpFileMtx);
        std::string text;
        for (const auto& excp : m_excpPtrVec)
        {
            try
            {
                if (excp)
                    std::rethrow_exception(excp);
            }
            catch(const std::exception& e)
            {
                text += constructMsg(e);
            }
            catch(...)
            {
                // A non-std exception must not escape this (destructor) path, whatever the report file does
                text += constructMsg(std::runtime_error("unknown (non-std) exception"));
            }
        }
        if (m_recordsDropped.load() > 0)
            text += constructMsg(std::runtime_error(std::to_string(m_recordsDropped.load()) + " log records were dropped (queue full, or record limit too small)"));
        if (m_excpDropped > 0)
            text += constructMsg(std::runtime_error(std::to_string(m_excpDropped) + " further exceptions were not stored (limit "
                                                    + std::to_string(maxStoredExceptions) + ")"));
        // No symlink at the final component, mode 0640 (LOG-01 / NEW-2); a refused open drops the report as before
        (void)detail::writeLogFile(filePathObj, detail::OpenMode::Append, text);
        fileLock.unlock();
    }
    catch (...)
    {
        // The report is lost; there is nowhere left to report that to
    }
}

