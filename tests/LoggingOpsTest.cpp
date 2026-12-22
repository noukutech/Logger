/**
 * @file LoggingOpsTest.cpp
 * @brief Shutdown and failure-path tests for the LoggingOps watcher/queue machinery.
 */
#include "LoggingOps.hpp"
#include "FileOps.hpp"
#include "CommonFunc.hpp"
#include "../src/SafeFile.hpp"   // internal helper under test

#include <atomic>
#include <chrono>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <future>
#include <mutex>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <sys/types.h>
#else
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

using namespace logger;
using namespace std::chrono_literals;

namespace
{
    // Minimal sink: counts written records, writes nowhere.
    class CountingSink : public LoggingOps
    {
        public:
            CountingSink() { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~CountingSink() override
            {
                stopWatcher();
                // Rejected-after-shutdown records are expected here; keep them out of the exception log file
                std::scoped_lock<std::mutex> lock(m_excpMtx);
                m_excpPtrVec.clear();
            }
            const std::string getClassId() const override { return "CountingSink"; }
            void shutdown() { stopWatcher(); }
            std::atomic<size_t> written{0};

        protected:
            void writeDataTo(const std::string_view data) override { push(data); }
            void writeToOutStreamObject(BufferQ&& dataQueue, std::exception_ptr&) override
            {
                written += dataQueue.size();
                std::this_thread::sleep_for(1ms);   // slow sink so the queue keeps refilling
            }
    };
}

namespace
{
    // Sink whose writer blocks until released, to observe flush() while a batch is in flight
    class GatedSink : public LoggingOps
    {
        public:
            GatedSink() { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~GatedSink() override { release(); stopWatcher(); }
            void shutdown() { stopWatcher(); }
            bool shuttingDown() { std::scoped_lock<std::mutex> lock(m_DataRecordsMtx); return m_shutAndExit.load(); }
            const std::string getClassId() const override { return "GatedSink"; }
            void release() { std::call_once(m_released, [this]() { m_gate.set_value(); }); }
            std::atomic<size_t> written{0};
            std::atomic<bool> writerEntered{false};

        protected:
            void writeDataTo(const std::string_view data) override { push(data); }
            void writeToOutStreamObject(BufferQ&& dataQueue, std::exception_ptr&) override
            {
                writerEntered = true;
                m_gateFuture.wait();
                written += dataQueue.size();
            }

        private:
            std::promise<void> m_gate;
            std::shared_future<void> m_gateFuture = m_gate.get_future().share();
            std::once_flag m_released;
    };
}

// Regression: shutdown accepted records until the queue happened to be empty, so steady
// producers could keep stopWatcher() from ever joining.
TEST(LoggingOpsShutdownTest, shutdownCompletesUnderLoadAndAccountsForEveryRecord)
{
    CountingSink sink;
    std::atomic<bool> stop{false};
    std::vector<size_t> attempts(4, 0);
    std::vector<std::thread> producers;
    for (size_t t = 0; t < attempts.size(); ++t)
    {
        producers.emplace_back([&, t]()
        {
            while (!stop)
            {
                sink.write(std::string_view("record"));
                ++attempts[t];
            }
        });
    }
    std::thread flusher([&]() { while (!stop) sink.flush(); });

    std::this_thread::sleep_for(50ms);
    std::promise<void> shutDown;
    auto shutDownFuture = shutDown.get_future();
    std::thread stopper([&]() { sink.shutdown(); shutDown.set_value(); });
    // Producers keep running while we wait: this is exactly the load that used to starve shutdown
    const bool returnedUnderLoad = shutDownFuture.wait_for(10s) == std::future_status::ready;

    // Clean up before asserting, so a failure reports instead of hanging (a real deadlock is bounded by the test runner)
    stop = true;
    for (auto& p : producers)
        p.join();
    flusher.join();
    stopper.join();

    EXPECT_TRUE(returnedUnderLoad) << "stopWatcher() did not return while producers were running";
    size_t total = 0;
    for (const auto a : attempts)
        total += a;
    // Every write was either written by the watcher or reported as rejected (stored, or counted once the cap is hit); none silently lost
    EXPECT_EQ(total, sink.written.load() + sink.getAllExceptions().size() + sink.getDroppedExceptionCount());
    EXPECT_GT(sink.written.load(), 0u);
}

// Waits up to `limit` for `cond`; returns whether it became true
template<typename Cond>
static bool waitFor(Cond cond, std::chrono::milliseconds limit)
{
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!cond() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(1ms);
    return cond();
}

// flush() must stay blocked until the batch holding its records is actually written.
TEST(LoggingOpsShutdownTest, flushWaitsForInFlightBatch)
{
    GatedSink sink;
    for (int i = 0; i < 10; ++i)
        sink.write(std::string_view("pending"));
    std::atomic<bool> flushed{false};
    std::thread flusher([&]() { sink.flush(); flushed = true; });

    const bool entered = waitFor([&]() { return sink.writerEntered.load(); }, 2000ms);
    std::this_thread::sleep_for(100ms);
    const bool flushedWhileGated = flushed;

    // Release and join before asserting, so a failed check cannot leave a joinable thread behind
    sink.release();
    flusher.join();

    EXPECT_TRUE(entered) << "watcher never picked up the batch";
    EXPECT_FALSE(flushedWhileGated) << "flush() returned before its batch was written";
    EXPECT_EQ(10u, sink.written.load());
}

// Regression: starting shutdown used to release a pending flush() before its batch was written.
TEST(LoggingOpsShutdownTest, shutdownDoesNotReleasePendingFlushEarly)
{
    GatedSink sink;
    for (int i = 0; i < 10; ++i)
        sink.write(std::string_view("pending"));
    std::atomic<bool> flushed{false};
    std::atomic<bool> stopped{false};
    std::thread flusher([&]() { sink.flush(); flushed = true; });
    const bool entered = waitFor([&]() { return sink.writerEntered.load(); }, 2000ms);

    std::thread stopper([&]() { sink.shutdown(); stopped = true; });
    // Shutdown must actually have begun while the batch is still gated, or this test proves nothing
    const bool shutdownBegan = waitFor([&]() { return sink.shuttingDown(); }, 2000ms);
    std::this_thread::sleep_for(50ms);
    const bool flushedDuringShutdown = flushed;
    const bool stoppedWhileGated = stopped;

    sink.release();
    flusher.join();
    stopper.join();

    EXPECT_TRUE(entered) << "watcher never picked up the batch";
    EXPECT_TRUE(shutdownBegan) << "shutdown flag was never observed while the writer was gated";
    EXPECT_FALSE(flushedDuringShutdown) << "shutdown released flush() before its batch was written";
    EXPECT_FALSE(stoppedWhileGated) << "stopWatcher() returned before the in-flight batch was written";
    EXPECT_EQ(10u, sink.written.load());
}

#ifndef _WIN32  // RLIMIT_FSIZE is POSIX; it lets the open succeed and makes later writes fail (EFBIG)
namespace
{
    // FileOps that drops its recorded exceptions on destruction, so the test leaves no exception log behind
    class QuietFileOps : public FileOps
    {
        public:
            using FileOps::FileOps;
            ~QuietFileOps() override
            {
                stopWatcher();
                std::scoped_lock<std::mutex> lock(m_excpMtx);
                m_excpPtrVec.clear();
            }
    };
}

// Regression: a write/close failure after a successful open was never checked, so records were dropped silently.
TEST(LoggingOpsFailureTest, writeFailureAfterOpenIsReportedAndFlushReturns)
{
    const auto dir = std::filesystem::temp_directory_path() / ("logger_efbig_" + CommonTestDataGenerator::generateRandomText(8));
    ASSERT_TRUE(std::filesystem::create_directory(dir));

    rlimit original{};
    ASSERT_EQ(0, getrlimit(RLIMIT_FSIZE, &original));
    auto previousHandler = std::signal(SIGXFSZ, SIG_IGN);   // get EFBIG instead of being killed
    rlimit limited = original;
    limited.rlim_cur = 4096;
    ASSERT_EQ(0, setrlimit(RLIMIT_FSIZE, &limited));

    bool sawError = false;
    {
        QuietFileOps file(64 * 1024 * 1024, "efbig.log", dir.string());
        for (int i = 0; i < 200; ++i)
            file.write(std::string(100, 'x'));   // ~20 KB, well past the 4 KB limit
        file.flush();   // must return even though the batch failed
        sawError = !file.getAllExceptions().empty();
        setrlimit(RLIMIT_FSIZE, &original);   // restore before anything else touches the filesystem
    }
    std::signal(SIGXFSZ, previousHandler);

    EXPECT_TRUE(sawError) << "write failure after open was not reported";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
}

namespace
{
    // Temp dir that is removed (and umask restored) on every exit path
    struct SecDir
    {
        std::filesystem::path dir = std::filesystem::temp_directory_path() / ("logger_sec_" + CommonTestDataGenerator::generateRandomText(8));
        mode_t oldMask;
        SecDir() : oldMask(::umask(0)) { std::filesystem::create_directories(dir); }
        ~SecDir() { ::umask(oldMask); std::error_code ec; std::filesystem::remove_all(dir, ec); }
    };

    std::string slurp(const std::filesystem::path& p)
    {
        std::ifstream in(p, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
}

// LOG-01: a symlink planted at the log path must not redirect log writes into the link target.
TEST(LoggingOpsSecurityTest, symlinkAtLogPathIsNotFollowed)
{
    SecDir sd;
    const auto victim = sd.dir / "victim.txt";
    { std::ofstream(victim) << "precious\n"; }
    std::filesystem::create_symlink(victim, sd.dir / "app.log");

    bool sawError = false;
    {
        QuietFileOps file(1024 * 1024, "app.log", sd.dir.string());
        file.write(std::string("record that must not reach the victim"));
        file.flush();
        sawError = !file.getAllExceptions().empty();
    }
    EXPECT_EQ("precious\n", slurp(victim));
    EXPECT_TRUE(sawError) << "the refused open was not reported";
}

// NEW-2: new log files are created 0640, not world-readable.
TEST(LoggingOpsSecurityTest, newLogFileIsCreatedWithMode0640)
{
    SecDir sd;   // umask is 0 here, so the mode is exactly what the library asked for
    {
        QuietFileOps file(1024 * 1024, "mode.log", sd.dir.string());
        file.write(std::string("hello"));
        file.flush();
    }
    struct stat st{};
    ASSERT_EQ(0, ::stat((sd.dir / "mode.log").c_str(), &st));
    EXPECT_EQ(0640, st.st_mode & 0777);
    EXPECT_EQ("hello\n", slurp(sd.dir / "mode.log"));
}

// A FIFO at the log path must be refused without blocking. Run the open helper in a child with an
// alarm, so a regression (e.g. losing O_NONBLOCK, which makes open(O_WRONLY) wait for a reader) fails
// the test instead of hanging it.
TEST(LoggingOpsSecurityTest, fifoIsRefusedByTheOpenHelperWithoutBlocking)
{
    SecDir sd;
    const auto fifo = sd.dir / "pipe.log";
    ASSERT_EQ(0, ::mkfifo(fifo.c_str(), 0600));
    const pid_t pid = ::fork();
    ASSERT_GE(pid, 0);
    if (pid == 0)
    {
        ::alarm(5);
        const auto r = logger::detail::writeLogFile(fifo, logger::detail::OpenMode::Append, "data");
        ::_exit(r == logger::detail::OpenResult::OpenFailed ? 0 : 1);
    }
    int status = 0;
    ASSERT_EQ(pid, ::waitpid(pid, &status, 0));
    EXPECT_TRUE(WIFEXITED(status) && WEXITSTATUS(status) == 0) << "helper blocked on or accepted a FIFO (status " << status << ")";
}

// Rotation reads the size of the symlink target. If that is over the threshold the symlink itself is
// moved to an archive name (rename does not follow it), but the target is never written.
TEST(LoggingOpsSecurityTest, overThresholdSymlinkTargetIsNotWrittenDuringRotation)
{
    SecDir sd;
    const auto victim = sd.dir / "victim.txt";
    { std::ofstream(victim) << std::string(4096, 'p'); }
    std::filesystem::create_symlink(victim, sd.dir / "rot.log");
    {
        QuietFileOps file(1024, "rot.log", sd.dir.string());   // threshold below the target's size
        file.write(std::string("record that must not reach the victim"));
        file.flush();
    }
    EXPECT_EQ(std::string(4096, 'p'), slurp(victim));

    // The symlink itself was rotated away to an archive name; a fresh regular file holds the record
    bool sawArchiveSymlink = false;
    for (const auto& entry : std::filesystem::directory_iterator(sd.dir))
        if (entry.is_symlink() && entry.path().filename() != "victim.txt")
            sawArchiveSymlink = true;
    EXPECT_TRUE(sawArchiveSymlink) << "rotation did not move the symlink to an archive name";
    ASSERT_TRUE(std::filesystem::is_regular_file(sd.dir / "rot.log")) << "no fresh log file after rotation";
    EXPECT_NE(std::string::npos, slurp(sd.dir / "rot.log").find("record that must not reach the victim"));
}
#endif

#include "LogHelper.hpp"
#include <cstring>

namespace
{
    // Fails any batch that contains a record starting with "old"; records everything else.
    class ContentFailSink : public LoggingOps
    {
        public:
            explicit ContentFailSink(bool failAll = false) : m_failAll(failAll) { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~ContentFailSink() override
            {
                stopWatcher();
                std::scoped_lock<std::mutex> lock(m_excpMtx);
                m_excpPtrVec.clear();   // expected failures; keep them out of the exception log file
            }
            const std::string getClassId() const override { return "ContentFailSink"; }
            size_t failureCount() { std::scoped_lock<std::mutex> lock(m_excpMtx); return m_excpPtrVec.size(); }
            std::atomic<size_t> terminalWrites{0};

        protected:
            void writeDataTo(const std::string_view data) override { push(data); }
            void writeToOutStreamObject(BufferQ&& dataQueue, std::exception_ptr& excpPtr) override
            {
                bool fail = m_failAll;
                bool sawTerminal = false;
                while (!dataQueue.empty())
                {
                    const char* rec = dataQueue.front().c_str();
                    if (std::strncmp(rec, "old", 3) == 0)
                        fail = true;
                    if (std::strncmp(rec, "terminal", 8) == 0)
                        sawTerminal = true;
                    dataQueue.pop();
                }
                if (fail)
                    excpPtr = std::make_exception_ptr(std::runtime_error("batch write failed"));
                else if (sawTerminal)
                    ++terminalWrites;
            }

        private:
            bool m_failAll;
    };
}

// Regression: success of the terminal (fatal/assert) record was inferred from a sink-wide error
// count, so a failure of an *older* queued batch during the pre-fatal drain sent a successfully
// written fatal record to stderr. The terminal record's own write result must decide.
TEST(TerminalRecordTest, olderBatchFailureDoesNotMarkTerminalRecordFailed)
{
    ContentFailSink sink;
    for (int i = 0; i < 10; ++i)
        sink.write(std::string_view("old-record"));   // queued, will fail when drained
    EXPECT_TRUE(persistTerminalRecord(sink, "terminal-record"));
    EXPECT_EQ(1u, sink.terminalWrites.load());
    EXPECT_GT(sink.failureCount(), 0u);   // the older batch did fail
}

// The record cap bounds the sink write; the emergency stderr copy of a record the sink could not store stays whole.
TEST(TerminalRecordTest, failedTerminalWriteWithTheRecordCapStillCopiesTheWholeRecordToStderr)
{
    ContentFailSink sink(/*failAll=*/true);
    QueueLimits l;
    l.maxRecordBytes = 20;
    sink.setQueueLimits(l);
    testing::internal::CaptureStderr();
    EXPECT_FALSE(persistTerminalRecord(sink, "terminal-" + std::string(100, 'z')));
    const auto err = testing::internal::GetCapturedStderr();
    EXPECT_NE(std::string::npos, err.find(std::string(100, 'z'))) << "the stderr copy was cut by the record cap";
}

TEST(TerminalRecordTest, failedTerminalWriteIsReported)
{
    ContentFailSink sink(/*failAll=*/true);
    EXPECT_FALSE(persistTerminalRecord(sink, "terminal-record"));
    EXPECT_EQ(0u, sink.terminalWrites.load());
    EXPECT_GT(sink.failureCount(), 0u);
}

// Fault injection replaces the global operator new, which sanitizer runtimes also replace, so this
// test is compiled only in non-sanitizer builds (plain release/debug on every platform and in CI).
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
#  define LOGGER_TEST_SANITIZED 1
#elif defined(__has_feature)
#  if __has_feature(address_sanitizer) || __has_feature(thread_sanitizer)
#    define LOGGER_TEST_SANITIZED 1
#  endif
#endif

#ifndef LOGGER_TEST_SANITIZED
#include <cstdlib>
#include <new>

namespace
{
    // Armed per thread: only the test thread's allocations fail, never the watcher's
    // (a throw there has no handler and would std::terminate).
    thread_local int t_failAfterChunkAllocs = -1;

    bool shouldFailChunkAlloc(std::size_t size)
    {
        // A queue node holding at least one record is at least one record in size
        if (t_failAfterChunkAllocs < 0 || size < bufferSize)
            return false;
        return t_failAfterChunkAllocs-- == 0;
    }

    class RecordingSink : public LoggingOps
    {
        public:
            RecordingSink() { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~RecordingSink() override { stopWatcher(); }
            const std::string getClassId() const override { return "RecordingSink"; }
            std::vector<std::string> written() { std::scoped_lock<std::mutex> l(m_mtx); return m_written; }
            // Records accepted but not yet written must equal what is actually queued
            bool accountingConsistent()
            {
                std::scoped_lock<std::mutex> l(m_DataRecordsMtx);
                return m_pushedSeq - m_writtenSeq == m_DataRecords.size();
            }
            std::size_t queuedBytes() { std::scoped_lock<std::mutex> l(m_DataRecordsMtx); return m_queuedBytes; }
            std::size_t queuedRecords() { std::scoped_lock<std::mutex> l(m_DataRecordsMtx); return m_DataRecords.size(); }
        protected:
            void writeDataTo(const std::string_view data) override { push(data); }
            void writeToOutStreamObject(BufferQ&& dataQueue, std::exception_ptr&) override
            {
                std::scoped_lock<std::mutex> l(m_mtx);
                while (!dataQueue.empty()) { m_written.emplace_back(dataQueue.front().c_str()); dataQueue.pop(); }
            }
        private:
            std::mutex m_mtx;
            std::vector<std::string> m_written;
    };
}

void* operator new(std::size_t size)
{
    if (shouldFailChunkAlloc(size))
        throw std::bad_alloc();
    if (void* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"   // deliberate: this pair is malloc/free based
#endif
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

// LOG-02: the exception log must keep one line per exception even if the text has a newline
// (file-sink errors can carry the configured path).
TEST(LoggingOpsChunkTest, exceptionLogEscapesNewlinesInWhat)
{
    namespace fs = std::filesystem;
    const auto oldCwd = fs::current_path();
    const auto dir = fs::temp_directory_path() / ("logger_excp_" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    // Restore the cwd and remove the temp dir on every exit path, including a failed ASSERT
    struct Cleanup
    {
        fs::path oldCwd, dir;
        ~Cleanup() { std::error_code ec; fs::current_path(oldCwd, ec); fs::remove_all(dir, ec); }
    } cleanup{oldCwd, dir};
    fs::current_path(dir);
    {
        RecordingSink sink;
        sink.addRaisedException(std::make_exception_ptr(std::runtime_error("path/a\nFORGED-LINE\x1b[31m")));
    }
    std::ifstream in(dir / "LoggingExceptionsList.txt");
    ASSERT_TRUE(in.is_open());
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    EXPECT_EQ(1, std::count(content.begin(), content.end(), '\n')) << content;
    EXPECT_EQ(std::string::npos, content.find('\x1b')) << content;
    EXPECT_NE(std::string::npos, content.find("path/a\\nFORGED-LINE\\x1b[31m")) << content;
}

#ifndef _WIN32
// Only regular files are valid log destinations: a device node is refused, not written to.
// Tested on the internal helper, because the sinks have other checks that would also fail here.
TEST(LoggingOpsSecurityTest, deviceNodeIsRefusedByTheOpenHelper)
{
    EXPECT_EQ(logger::detail::OpenResult::OpenFailed,
              logger::detail::writeLogFile("/dev/null", logger::detail::OpenMode::Append, "data"));
}

// LOG-01 for the exception log: a symlink at LoggingExceptionsList.txt must not be followed.
TEST(LoggingOpsSecurityTest, symlinkAtExceptionLogIsNotFollowed)
{
    SecDir sd;
    const auto victim = sd.dir / "victim.txt";
    { std::ofstream(victim) << "precious\n"; }
    std::filesystem::create_symlink(victim, sd.dir / "LoggingExceptionsList.txt");
    const auto oldCwd = std::filesystem::current_path();
    struct Restore { std::filesystem::path p; ~Restore() { std::error_code ec; std::filesystem::current_path(p, ec); } } restore{oldCwd};
    std::filesystem::current_path(sd.dir);
    {
        RecordingSink sink;
        sink.addRaisedException(std::make_exception_ptr(std::runtime_error("must not reach the victim")));
    }
    EXPECT_EQ("precious\n", slurp(victim));
}

// A non-std exception queued while the report file is refused must not escape the destructor.
TEST(LoggingOpsSecurityTest, nonStdExceptionWithRefusedReportFileDoesNotTerminate)
{
    SecDir sd;
    std::filesystem::create_symlink(sd.dir / "elsewhere", sd.dir / "LoggingExceptionsList.txt");
    const auto oldCwd = std::filesystem::current_path();
    struct Restore { std::filesystem::path p; ~Restore() { std::error_code ec; std::filesystem::current_path(p, ec); } } restore{oldCwd};
    std::filesystem::current_path(sd.dir);
    EXPECT_NO_THROW({
        RecordingSink sink;
        sink.addRaisedException(std::make_exception_ptr(42));
    });
}

// P6: stored exceptions are capped; the overflow is counted and reported, not stored.
TEST(LoggingOpsSecurityTest, storedExceptionsAreCappedAndOverflowIsReported)
{
    SecDir sd;
    const auto oldCwd = std::filesystem::current_path();
    struct Restore { std::filesystem::path p; ~Restore() { std::error_code ec; std::filesystem::current_path(p, ec); } } restore{oldCwd};
    std::filesystem::current_path(sd.dir);
    constexpr std::size_t extra = 476;
    {
        RecordingSink sink;
        for (std::size_t i = 0; i < LoggingOps::maxStoredExceptions + extra; ++i)
            sink.addRaisedException(std::make_exception_ptr(std::runtime_error("e" + std::to_string(i))));
        EXPECT_EQ(LoggingOps::maxStoredExceptions, sink.getAllExceptions().size());
        EXPECT_EQ(extra, sink.getDroppedExceptionCount());
    }
    const auto report = slurp(sd.dir / "LoggingExceptionsList.txt");
    EXPECT_NE(std::string::npos, report.find("e0\n"));                                  // the first ones are kept
    EXPECT_EQ(std::string::npos, report.find("e" + std::to_string(LoggingOps::maxStoredExceptions) + "\n"));   // the overflow is not
    EXPECT_NE(std::string::npos, report.find(std::to_string(extra) + " further exceptions were not stored"));
}

// The exception log itself is created 0640.
TEST(LoggingOpsSecurityTest, exceptionLogIsCreatedWithMode0640)
{
    SecDir sd;
    const auto oldCwd = std::filesystem::current_path();
    struct Restore { std::filesystem::path p; ~Restore() { std::error_code ec; std::filesystem::current_path(p, ec); } } restore{oldCwd};
    std::filesystem::current_path(sd.dir);
    {
        RecordingSink sink;
        sink.addRaisedException(std::make_exception_ptr(std::runtime_error("recorded")));
    }
    struct stat st{};
    ASSERT_EQ(0, ::stat((sd.dir / "LoggingExceptionsList.txt").c_str(), &st));
    EXPECT_EQ(0640, st.st_mode & 0777);
}
#endif

// Pins the chunk/NUL contract the string-backed queue must keep: a chunk ends at its first '\0'
// when written, and the next chunk still starts at byte bufferSize - 1 of the record.
TEST(LoggingOpsChunkTest, embeddedNulEndsItsChunkAndNextChunkStartsAtBoundary)
{
    RecordingSink sink;
    std::string rec(100, 'a');
    rec.push_back('\0');
    rec.append(5000, 'b');                       // chunk 0: 100 'a', NUL, then text hidden by the NUL
    sink.write(std::string_view(rec));
    sink.flush();
    const auto out = sink.written();
    ASSERT_EQ(2u, out.size());
    EXPECT_EQ(std::string(100, 'a'), out[0]);
    EXPECT_EQ(std::string(rec.size() - (bufferSize - 1), 'b'), out[1]);
}

// Regression: push() added all chunks to m_pushedSeq only after every chunk was stored. If a later
// chunk's allocation threw, the stored chunks were written but never counted as accepted, so
// m_writtenSeq ran ahead and a later flush() could return before its own record was attempted.
TEST(LoggingOpsFaultTest, partialPushStillCountsStoredChunks)
{
    RecordingSink sink;
    // 17 chunks: crosses a deque block boundary with both libc++ (16 records/block) and
    // libstdc++ (1 record/node), so the second large allocation fails mid-record on both.
    const std::string big(17 * (bufferSize - 1), 'x');
    t_failAfterChunkAllocs = 1;
    EXPECT_THROW(sink.write(std::string_view(big)), std::bad_alloc);
    t_failAfterChunkAllocs = -1;
    EXPECT_TRUE(sink.accountingConsistent()) << "stored chunks were not counted as accepted";
    // The chunks stored before the throw are full-size; their bytes must be in the queue's byte count
    EXPECT_EQ(sink.queuedRecords() * (bufferSize - 1), sink.queuedBytes()) << "stored chunks were not counted in the queued bytes";

    sink.write(std::string_view("after-partial-push"));
    sink.flush();
    const auto got = sink.written();
    ASSERT_FALSE(got.empty());
    EXPECT_EQ("after-partial-push", got.back()) << "flush() returned before its own record was written";
}

// Regression: a partial push that crossed the 256-record wake-up threshold and then threw skipped
// the watcher notification, so accepted records waited for some later write or flush.
TEST(LoggingOpsFaultTest, partialPushPastThresholdWakesWatcher)
{
    RecordingSink sink;
    for (int i = 0; i < 255; ++i)
        sink.write(std::string_view("pre"));          // one below the threshold: watcher stays asleep
    // 40 chunks; the fault lands after at least one more chunk is stored on both libc++ and libstdc++
    const std::string big(40 * (bufferSize - 1), 'x');
    t_failAfterChunkAllocs = 1;
    EXPECT_THROW(sink.write(std::string_view(big)), std::bad_alloc);
    t_failAfterChunkAllocs = -1;

    // No flush(): the threshold alone must have woken the watcher
    bool drained = false;
    for (int i = 0; i < 3000 && !drained; ++i)
    {
        drained = sink.written().size() >= 256;
        if (!drained)
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    EXPECT_TRUE(drained) << "watcher was not woken after a partial push crossed the threshold";
}
#endif  // LOGGER_TEST_SANITIZED

// ---- Item 6: bounded queue, overflow policy, maximum record length ----
namespace
{
    // GatedSink that leaves no drop counter or exception behind, so its destructor writes no report file
    class QuietGate : public GatedSink
    {
        public:
            ~QuietGate() override
            {
                release();
                stopWatcher();
                m_recordsDropped = 0;
                std::scoped_lock<std::mutex> lock(m_excpMtx);
                m_excpPtrVec.clear();
            }
    };

    class QuietCounter : public CountingSink
    {
        public:
            ~QuietCounter() override { stopWatcher(); m_recordsDropped = 0; }
    };

    // Exposes the three configuration fields under the queue mutex
    class ConfigSink : public LoggingOps
    {
        public:
            ConfigSink() { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~ConfigSink() override { stopWatcher(); }
            const std::string getClassId() const override { return "ConfigSink"; }
            QueueLimits config()
            {
                std::scoped_lock<std::mutex> lock(m_DataRecordsMtx);
                return limits(m_maxQueuedBytes, m_maxRecordBytes.load(), m_overflowPolicy);
            }
        protected:
            void writeDataTo(const std::string_view data) override { push(data); }
            void writeToOutStreamObject(BufferQ&&, std::exception_ptr&) override {}
        private:
            static QueueLimits limits(const size_t q, const size_t r, const OverflowPolicy p) { QueueLimits l; l.maxQueuedBytes = q; l.maxRecordBytes = r; l.policy = p; return l; }
    };

    // Calls writeRecordNow and keeps what the sink was asked to write
    class NowSink : public LoggingOps
    {
        public:
            NowSink() { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~NowSink() override { stopWatcher(); }
            const std::string getClassId() const override { return "NowSink"; }
            bool now(const std::string& record) { return writeRecordNow(record); }
            std::vector<std::string> out;
        protected:
            void writeDataTo(const std::string_view data) override { push(data); }
            void writeToOutStreamObject(BufferQ&& q, std::exception_ptr&) override
            {
                while (!q.empty()) { out.emplace_back(q.front()); q.pop(); }
            }
    };

    // Records what write() hands to writeDataTo (after truncation), without queueing
    class CaptureSink : public LoggingOps
    {
        public:
            CaptureSink() { m_watcher = std::thread([this]() { keepWatchAndPull(); }); }
            ~CaptureSink() override { stopWatcher(); }
            const std::string getClassId() const override { return "CaptureSink"; }
            std::vector<std::string> captured;
            void forgetDrops() { m_recordsDropped = 0; }

        protected:
            void writeDataTo(const std::string_view data) override { captured.emplace_back(data); }
            void writeToOutStreamObject(BufferQ&&, std::exception_ptr&) override {}
    };

    QueueLimits limits(const size_t queued, const size_t record, const OverflowPolicy policy)
    {
        QueueLimits l;
        l.maxQueuedBytes = queued;
        l.maxRecordBytes = record;
        l.policy = policy;
        return l;
    }

    // Writes ten 40-byte records per thread and counts the ones accepted
    struct Producers
    {
        std::atomic<int> accepted{0};
        std::vector<std::future<void>> done;

        void start(QuietGate& sink, const int threads = 1)
        {
            for (int t = 0; t < threads; ++t)
                done.push_back(std::async(std::launch::async, [this, &sink]
                {
                    for (int i = 0; i < 10; ++i)
                    {
                        sink.write(std::string(40, 'a' + i));
                        ++accepted;
                    }
                }));
        }

        // With the writer gated: 2 records fill the 100-byte bound, the watcher takes them into the gate, 2 more fill it
        // again, and everything after is blocked. Waits for that state instead of sleeping a fixed time, so a slow runner
        // is not mistaken for a failure; fewer than 4 accepted means producers are not woken when the watcher pops a batch.
        bool blockedBehindTheGate()
        {
            const auto deadline = std::chrono::steady_clock::now() + 10s;
            while (accepted.load() < 4 && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(1ms);
            std::this_thread::sleep_for(100ms);   // and it stays there
            return accepted.load() == 4 && !anyDone();
        }

        bool anyDone()
        {
            for (auto& f : done)
                if (f.wait_for(0ms) == std::future_status::ready)
                    return true;
            return false;
        }

        bool allDoneWithin(const std::chrono::seconds limit)
        {
            const auto deadline = std::chrono::steady_clock::now() + limit;
            for (auto& f : done)
                if (f.wait_until(deadline) != std::future_status::ready)
                    return false;
            return true;
        }
    };

    // Declared after the producers, so it runs first when a failed assertion leaves the test early: it opens the gate and
    // shuts the sink down, which also releases blocked producers, so the futures can finish instead of hanging the run.
    struct Unstall
    {
        QuietGate& sink;
        ~Unstall() { sink.release(); sink.shutdown(); }
    };

    // Process CPU time (user + system); std::clock() is wall time on Windows UCRT, so it cannot show idleness there
    double processCpuMs()
    {
#ifdef _WIN32
        FILETIME created, exited, kernel, user;
        GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user);
        const auto ms = [](const FILETIME& f)
        { return static_cast<double>((static_cast<unsigned long long>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 10000.0; };
        return ms(kernel) + ms(user);
#else
        rusage ru{};
        getrusage(RUSAGE_SELF, &ru);
        const auto ms = [](const timeval& t) { return 1000.0 * static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_usec) / 1000.0; };
        return ms(ru.ru_utime) + ms(ru.ru_stime);
#endif
    }
}

TEST(LoggingOpsBoundTest, dropNewestDiscardsAndCountsWhenTheQueueIsFull)
{
    QuietGate sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::DropNewest));
    for (int i = 0; i < 10; ++i)
        sink.write(std::string(40, 'a' + i));
    EXPECT_GE(sink.getDroppedRecordCount(), 1u) << "the third 40-byte record cannot fit in 100 bytes";
    sink.release();
    sink.flush();
    EXPECT_EQ(10u, sink.written.load() + sink.getDroppedRecordCount()) << "a record was neither written nor counted as dropped";
}

TEST(LoggingOpsBoundTest, blockPolicyHoldsTheProducerUntilTheWatcherDrains)
{
    QuietGate sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::Block));
    Producers producers;
    Unstall unstall{sink};
    producers.start(sink);
    ASSERT_TRUE(producers.blockedBehindTheGate()) << "the producer was not held back by the full queue, accepted " << producers.accepted.load();
    sink.release();
    ASSERT_TRUE(producers.allDoneWithin(10s)) << "the producer never resumed after the queue drained";
    sink.flush();
    EXPECT_EQ(10u, sink.written.load());
    EXPECT_EQ(0u, sink.getDroppedRecordCount());
}

TEST(LoggingOpsBoundTest, shutdownReleasesABlockedProducer)
{
    QuietGate sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::Block));
    Producers producers;
    Unstall unstall{sink};
    producers.start(sink);
    ASSERT_TRUE(producers.blockedBehindTheGate());
    std::thread stopper([&] { sink.shutdown(); });   // joins the watcher, which is held by the gate
    const bool released = producers.allDoneWithin(10s);
    sink.release();
    stopper.join();
    EXPECT_TRUE(released) << "a blocked producer was not released by shutdown";
}

// The byte count restarts when the watcher takes a batch: after a flush the whole bound is free again.
TEST(LoggingOpsBoundTest, theBoundIsFreeAgainAfterTheWatcherDrains)
{
    CountingSink sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::DropNewest));
    sink.write(std::string(40, 'a'));
    sink.write(std::string(40, 'b'));
    sink.flush();
    sink.write(std::string(40, 'c'));
    sink.write(std::string(40, 'd'));   // 80 queued again: fits; a stale byte count would drop it
    sink.flush();
    EXPECT_EQ(0u, sink.getDroppedRecordCount());
    EXPECT_EQ(4u, sink.written.load());
}

// A record larger than the whole bound can never fit: it is dropped and counted at once, never copied in, never waited for.
TEST(LoggingOpsBoundTest, aRecordLargerThanTheWholeBoundIsDroppedUnderEitherPolicy)
{
    for (const auto policy : {OverflowPolicy::Block, OverflowPolicy::DropNewest})
    {
        QuietCounter sink;
        sink.setQueueLimits(limits(10, 0, policy));
        auto done = std::async(std::launch::async, [&] { sink.write(std::string(100, 'x')); sink.write("ok"); sink.flush(); });
        if (done.wait_for(10s) != std::future_status::ready)
        {
            ADD_FAILURE() << "an oversized record waited forever";
            sink.shutdown();
            done.wait();
            return;
        }
        EXPECT_EQ(1u, sink.written.load()) << "only the record that fits may be written";
        EXPECT_EQ(1u, sink.getDroppedRecordCount());
    }
}

// A producer blocked under Block must follow a later switch to DropNewest even though the writer is still stalled.
TEST(LoggingOpsBoundTest, aBlockedProducerFollowsASwitchToDropNewest)
{
    QuietGate sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::Block));
    Producers producers;
    Unstall unstall{sink};
    producers.start(sink);
    ASSERT_TRUE(producers.blockedBehindTheGate());
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::DropNewest));
    EXPECT_TRUE(producers.allDoneWithin(10s)) << "the producer stayed blocked after the switch to DropNewest";
    EXPECT_GE(sink.getDroppedRecordCount(), 1u);
}

// Concurrent setters must publish one complete configuration at a time, never a mix of two.
TEST(LoggingOpsBoundTest, concurrentSettersPublishOneCompleteConfigurationAtATime)
{
    ConfigSink sink;
    const auto a = limits(1000, 100, OverflowPolicy::Block);
    const auto b = limits(2000, 200, OverflowPolicy::DropNewest);
    const auto same = [](const QueueLimits& x, const QueueLimits& y)
    { return x.maxQueuedBytes == y.maxQueuedBytes && x.maxRecordBytes == y.maxRecordBytes && x.policy == y.policy; };
    std::atomic<bool> go{false}, stop{false};
    std::atomic<int> mixed{0};
    auto spin = [&](const QueueLimits& l) { while (!go) {} for (int i = 0; i < 20000; ++i) sink.setQueueLimits(l); };
    std::thread t1(spin, std::cref(a)), t2(spin, std::cref(b));
    std::thread reader([&]
    {
        while (!go) {}
        while (!stop)
        {
            const auto got = sink.config();
            // The record cap lives outside the mutex's guarded fields but is written inside it, so a locked read sees a pair
            if (!same(got, a) && !same(got, b) && (got.maxQueuedBytes != 0 || got.maxRecordBytes != 0))
                ++mixed;
        }
    });
    go = true;
    t1.join();
    t2.join();
    stop = true;
    reader.join();
    EXPECT_EQ(0, mixed.load()) << "a reader saw a mix of two configurations";
}

namespace
{
    // GatedSink that can start shutdown and lift the bound in one critical section
    class ShutGate : public QuietGate
    {
        public:
            void shutdownAndUnbound()
            {
                {
                    std::scoped_lock<std::mutex> lock(m_DataRecordsMtx);
                    m_shutAndExit = true;
                    m_maxQueuedBytes = 0;   // space is "free" and shutdown is set when the producer wakes
                }
                m_DataRecordsCv.notify_all();
            }
    };
}

// A blocked producer woken to find free space *and* a shutdown must be rejected, not enqueued behind an exited watcher.
TEST(LoggingOpsBoundTest, aBlockedProducerWokenByFreedSpaceDuringShutdownIsRejected)
{
    ShutGate sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::Block));
    Producers producers;
    Unstall unstall{sink};
    producers.start(sink);
    ASSERT_TRUE(producers.blockedBehindTheGate());
    sink.shutdownAndUnbound();
    ASSERT_TRUE(producers.allDoneWithin(10s));
    sink.release();
    sink.shutdown();
    EXPECT_EQ(4u, sink.written.load()) << "records submitted after shutdown started were enqueued";
}

// Two producers blocked behind a stalled writer must sleep, not wake each other in a loop.
TEST(LoggingOpsBoundTest, blockedProducersDoNotBurnCpuWhileTheWriterIsStalled)
{
    QuietGate sink;
    sink.setQueueLimits(limits(100, 0, OverflowPolicy::Block));
    Producers producers;
    Unstall unstall{sink};
    producers.start(sink, 2);
    ASSERT_TRUE(producers.blockedBehindTheGate()) << "accepted " << producers.accepted.load();
    const auto cpu0 = processCpuMs();
    std::this_thread::sleep_for(600ms);
    const auto cpuMs = processCpuMs() - cpu0;
    EXPECT_LT(cpuMs, 150.0) << "blocked producers spun for " << cpuMs << " ms of CPU in 600 ms";
    sink.release();
    EXPECT_TRUE(producers.allDoneWithin(10s));
}

// The record limit applies to the synchronous fatal/assert path too.
TEST(LoggingOpsBoundTest, writeRecordNowHonoursTheRecordLimit)
{
    NowSink sink;
    sink.setQueueLimits(limits(0, 40, OverflowPolicy::DropNewest));
    EXPECT_TRUE(sink.now(std::string(100, 'x')));
    ASSERT_EQ(1u, sink.out.size());
    EXPECT_EQ(40u, sink.out[0].size());
    EXPECT_EQ("...[truncated]", sink.out[0].substr(26));
    EXPECT_EQ(1u, sink.getTruncatedRecordCount());
}

TEST(LoggingOpsBoundTest, aLimitEqualToTheMarkerKeepsTheMarkerAlone)
{
    CaptureSink sink;
    sink.setQueueLimits(limits(0, 14, OverflowPolicy::DropNewest));
    sink.write(std::string(50, 'x'));
    ASSERT_EQ(1u, sink.captured.size());
    EXPECT_EQ("...[truncated]", sink.captured[0]);
}

TEST(LoggingOpsBoundTest, aLimitWithNoRoomForAWholeCharacterDropsAndCountsTheRecord)
{
    CaptureSink sink;
    sink.setQueueLimits(limits(0, 1, OverflowPolicy::DropNewest));
    sink.write("\xC3\xA9\xC3\xA9");   // two 2-byte characters; one byte fits no character
    EXPECT_TRUE(sink.captured.empty());
    EXPECT_EQ(1u, sink.getDroppedRecordCount());
    EXPECT_EQ(0u, sink.getTruncatedRecordCount());
    sink.forgetDrops();   // keep the destructor from writing a report file
}

TEST(LoggingOpsBoundTest, defaultLimitsChangeNothing)
{
    CountingSink sink;
    for (int i = 0; i < 2000; ++i)
        sink.write(std::string(200, 'x'));
    sink.flush();
    EXPECT_EQ(2000u, sink.written.load());
    EXPECT_EQ(0u, sink.getDroppedRecordCount());
    EXPECT_EQ(0u, sink.getTruncatedRecordCount());
}

TEST(LoggingOpsBoundTest, longRecordsAreTruncatedWithAMarker)
{
    CaptureSink sink;
    sink.setQueueLimits(limits(0, 40, OverflowPolicy::DropNewest));
    sink.write(std::string(100, 'x'));
    sink.write(std::string(40, 'y'));   // exactly at the limit: untouched
    sink.write(std::string("short"));
    ASSERT_EQ(3u, sink.captured.size());
    EXPECT_EQ(40u, sink.captured[0].size());
    EXPECT_EQ("...[truncated]", sink.captured[0].substr(40 - 14));
    EXPECT_EQ(std::string(40, 'y'), sink.captured[1]);
    EXPECT_EQ("short", sink.captured[2]);
    EXPECT_EQ(1u, sink.getTruncatedRecordCount());
}

TEST(LoggingOpsBoundTest, truncationNeverSplitsAUtf8Sequence)
{
    CaptureSink sink;
    sink.setQueueLimits(limits(0, 41, OverflowPolicy::DropNewest));
    std::string text;
    for (int i = 0; i < 60; ++i)
        text += "\xC3\xA9";   // 2-byte 'e acute', 120 bytes
    sink.write(text);
    ASSERT_EQ(1u, sink.captured.size());
    const auto& out = sink.captured[0];
    ASSERT_GT(out.size(), 14u);
    const auto body = out.substr(0, out.size() - 14);
    EXPECT_EQ("...[truncated]", out.substr(out.size() - 14));
    EXPECT_EQ(0u, body.size() % 2) << "a 2-byte sequence was cut in half";
    for (size_t i = 0; i < body.size(); i += 2)
        EXPECT_EQ("\xC3\xA9", body.substr(i, 2));
}

TEST(LoggingOpsBoundTest, aLimitShorterThanTheMarkerCutsWithoutIt)
{
    CaptureSink sink;
    sink.setQueueLimits(limits(0, 10, OverflowPolicy::DropNewest));
    sink.write(std::string(50, 'x'));
    ASSERT_EQ(1u, sink.captured.size());
    EXPECT_EQ(std::string(10, 'x'), sink.captured[0]);
}

#ifndef _WIN32
// The number of dropped records reaches the exception log, so loss is never silent.
TEST(LoggingOpsBoundTest, droppedRecordsAreReportedInTheExceptionLog)
{
    SecDir sd;
    const auto oldCwd = std::filesystem::current_path();
    struct Restore { std::filesystem::path p; ~Restore() { std::error_code ec; std::filesystem::current_path(p, ec); } } restore{oldCwd};
    std::filesystem::current_path(sd.dir);
    {
        GatedSink sink;
        sink.setQueueLimits(limits(100, 0, OverflowPolicy::DropNewest));
        for (int i = 0; i < 10; ++i)
            sink.write(std::string(40, 'a' + i));
        ASSERT_GE(sink.getDroppedRecordCount(), 1u);
        sink.release();
    }
    EXPECT_NE(std::string::npos, slurp(sd.dir / "LoggingExceptionsList.txt").find("log records were dropped (queue full, or record limit too small)"));
}
#endif
