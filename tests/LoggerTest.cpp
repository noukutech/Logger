//leaks --atExit --list -- ./build-test/logger_tests --gtest_shuffle --gtest_repeat=3 --gtest_filter="LoggerTest.*"
//leaks --atExit --list -- ./build-test/logger_tests --gtest_shuffle --gtest_repeat=3 --gtest_filter=LoggerTest.testForStdFunctionObject
//valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes --verbose --log-file=valgrind.log ./build-test/logger_tests

#include "CommonFunc.hpp"
#include "Logger.hpp"
#include "LOGGER_MACROS.hpp"
#include "FileOps.hpp"
#include "ConsoleOps.hpp"

#include <array>
#include <atomic>
#include <thread>
#include <type_traits>
#include <future>
#include <functional>
#include <any>

using namespace logger;

// True when the library was built with the file sink; sink-output assertions need the console sink.
static bool fileSinkActive()
{
    return nullptr != dynamic_cast<FileOps*>(&logger::loggingOps);
}

// Captures stdout for one test body. Scoped (not fixture-wide) so death-test children, which
// rerun fixture SetUp but abort before TearDown, never open a capture file.
class SinkCapture
{
    public:
        SinkCapture() { testing::internal::CaptureStdout(); }
        ~SinkCapture() { (void)drain(); (void)testing::internal::GetCapturedStdout(); }
        SinkCapture(const SinkCapture&) = delete;
        SinkCapture& operator=(const SinkCapture&) = delete;
        // Everything the console sink wrote since the last call; capture is then restarted.
        static std::string drain()
        {
            logger::loggingOps.flush();
            auto out = testing::internal::GetCapturedStdout();
            testing::internal::CaptureStdout();
            return out;
        }
};

#define SKIP_IF_FILE_SINK() do { if (fileSinkActive()) GTEST_SKIP() << "asserts console sink output"; } while (0)

// Everything the console sink wrote since the last call; capture is then restarted.
// The sink is flushed first so records from other threads are included.
static std::string drainSinkOutput() { return SinkCapture::drain(); }

// A formatter that logs while it is being formatted (nested log call on the same thread).
struct NestedLogger { int v; };
template <> struct std::formatter<NestedLogger> : std::formatter<int>
{
    auto format(const NestedLogger& n, std::format_context& ctx) const
    {
        LOG_INFO("INNER-BODY {}", n.v);
        return std::formatter<int>::format(n.v, ctx);
    }
};

// Logs from its destructor; used to check logging during thread-local teardown.
struct LogsOnDestroy
{
    ~LogsOnDestroy() { LOG_INFO("DTOR-BODY"); }
};

class LoggerTest : public CommonTestDataGenerator
{
    protected:

    public:
        std::vector<std::string_view> logTypeStringVec = 
            { "ERR", "INF", "WARN", "DBG", "FATAL", "ASRT", "DEFAULT" };

        std::vector<logger::LOG_TYPE> logTypeVec = 
        {   LOG_TYPE::LOG_ERR,
            LOG_TYPE::LOG_INFO,
            LOG_TYPE::LOG_WARN,
            LOG_TYPE::LOG_DBG,
            LOG_TYPE::LOG_FATAL,
            LOG_TYPE::LOG_ASSERT,
            LOG_TYPE::LOG_DEFAULT
        };
        static void assertionDeathTest()
        {
            LOG_ASSERT(2 > 3);
        }
        static void assertionMsgDeathTest()
        {
            LOG_ASSERT(0.62f < -0.51f, "Death at the end");
        }
        static void fatalDeathTest()
        {
            LOG_FATAL("FATAL error at line {}", __LINE__);
        }
        static void testLoggedData(
            const LOG_TYPE& expLogType,
            const std::string_view prettyFuncName,
            const std::string_view marker,
            const std::string_view logMsg = "") noexcept
        {
            const std::string logStream = drainSinkOutput();
            std::ostringstream oss;
            oss << std::this_thread::get_id();
            EXPECT_TRUE(logStream.find(oss.str()) != std::string::npos)
                << "oss.str() = " << oss.str() << ", " << "logStream = " << logStream;
            std::string fileName = __FILE__;
            //Remove the parent directory name from the file name (if any)
            auto dirPos = fileName.rfind(FORWARD_SLASH);
            if (std::string::npos != dirPos)
            {
                fileName = fileName.substr(dirPos + 1);
            }
            std::ostringstream().swap(oss);
            oss << fileName;
            EXPECT_TRUE(logStream.find(oss.str()) != std::string::npos)
                << "oss.str() = " << oss.str() << ", " << "logStream = " << logStream;

            EXPECT_TRUE(logStream.find(Logger::covertLogTypeEnumToString(expLogType)) != std::string::npos);
            ASSERT_TRUE(std::string::npos != prettyFuncName.find(":"));
            auto className = prettyFuncName.substr(0, prettyFuncName.find_first_of(":"));
            className = className.substr(className.rfind(" ") + 1);
            auto funcNameWithoutClassName = prettyFuncName.substr(prettyFuncName.find_last_of(":") + 1);
            funcNameWithoutClassName = funcNameWithoutClassName.substr(0, funcNameWithoutClassName.find_first_of("("));

            EXPECT_TRUE(logStream.find(className) != std::string::npos) << "className = " << className << std::endl;
            EXPECT_TRUE(logStream.find(funcNameWithoutClassName) != std::string::npos) << "funcNameWithoutClassName = " << funcNameWithoutClassName;
            EXPECT_TRUE(logStream.find(marker) != std::string::npos);

            if (!logMsg.empty())
            {
                EXPECT_TRUE(logStream.find(logMsg) != std::string::npos);
            }
        }
        static int* funcReturningPointer(const int val1, const int val2) noexcept
        {
            LOG_ENTRY();
            static std::unique_ptr<int> pRetVal = std::make_unique<int>(0);
            *pRetVal = val1 * val2;    // static init runs once; assign every call so results don't leak across tests
            LOG_EXIT();
            return pRetVal.get();
        }
        static std::unique_ptr<std::string> funcReturnUniquePtr() noexcept
        {
            LOG_ENTRY();
            LOG_EXIT();
            return std::make_unique<std::string>("LoggerTesting");
        }
        static std::unique_ptr<int> funcReturnIntUniquePtr(const int val1, const int val2) noexcept
        {
            LOG_ENTRY();
            LOG_EXIT();
            return std::make_unique<int>(val1 * val2);
        }
        template <typename F, typename ...Args>
        static std::any submit(F&& f, Args&&... args)
        {
            LOG_ENTRY_DBG();
            using Result = std::invoke_result_t<F, Args...>;
            auto boundFunc = std::bind(std::forward<F>(f), std::forward<Args>(args)...);
            // Wrap the bound function in a packaged_task that returns std::any
            // The lambda inside the packaged_task handles both void and non-void return types
            // by checking if Result is void at compile time. Use constructor as assignment or
            // copy initialization does not work with std::packaged_task.
            std::packaged_task<std::any()> packagedTask(
            [boundFunc]() -> std::any
            {
                if constexpr (std::is_void_v<Result>)
                {
                    boundFunc();
                    return std::any{};
                }
                else
                {
                    return boundFunc();
                }
            });
            std::any result;
            if (packagedTask.valid())
            {
                packagedTask();
                auto future = packagedTask.get_future();
                if (future.valid())
                    result = future.get();
                else
                    result = std::any{};
            }
            LOG_EXIT_DBG();
            return result;
        }
};

class LoggerTestObj final : public Logger
{
    LoggerTestObj() = delete;
    LoggerTestObj(const std::string_view timeFormat)
        : Logger(timeFormat)
    {}

    ~LoggerTestObj() = default;
    LoggerTestObj(const LoggerTestObj& rhs) = delete;
    LoggerTestObj(LoggerTestObj&& rhs) = delete;
    LoggerTestObj& operator=(const LoggerTestObj& rhs) = delete;
    LoggerTestObj& operator=(LoggerTestObj&& rhs) = delete;
};

TEST_F(LoggerTest, testLogTypeStringToEnum)
{
    for (size_t idx = 0; idx < logTypeVec.size(); ++idx)
        EXPECT_EQ(logTypeVec[idx], Logger::convertStringToLogTypeEnum(logTypeStringVec[idx]));
}

TEST_F(LoggerTest, testLogTypeEnumToString)
{
    for (size_t idx = 0; idx < logTypeVec.size(); ++idx)
        EXPECT_EQ(Logger::covertLogTypeEnumToString(logTypeVec[idx]), logTypeStringVec[idx]);
}

TEST_F(LoggerTest, testLogList)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::uintmax_t maxTextSize = 10;
    std::vector<std::string> dataVec;
    std::list<std::string> dataList;
    for (auto cnt = 0; cnt < 5; ++cnt)
    {
        dataVec.push_back(generateRandomText(maxTextSize));
        dataList.push_back(generateRandomText(maxTextSize));
    }

    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    LOG_LIST(dataVec, "Testing log msgs for list of size {:d}", dataVec.size());
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, FORWARD_ANGLES);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    LOG_LIST(dataList, "Testing log msgs for list of size {:d}", dataVec.size());
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
}

/**
 * @note The following three tests should be marked disabled
 * while running all the test cases for this test suite.
 * Reasone being, assertion failure testing in a multithreaded
 * enviornment is not guranteed to work as expected always without
 * causing a deadlock. Eveven with the death test style
 * set to threadsafe. So if you want to test the assertion failure,
 * you can enable these tests and run them separately in isolation for each test.
 * @see https://github.com/google/googletest/blob/main/docs/advanced.md#death-tests-and-threads
 * for more details.
 */
TEST_F(LoggerTest, testAssertion)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ASSERT_DEATH(assertionDeathTest(), "");
}

TEST_F(LoggerTest, testAssertionWithMsg)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ASSERT_DEATH(assertionMsgDeathTest(), "");
}

TEST_F(LoggerTest, testFatalError)
{
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    ASSERT_DEATH(fatalDeathTest(), "");
}

TEST_F(LoggerTest, testLogEntryExit)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    LOG_ENTRY();
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, FORWARD_ANGLES);
    LOG_EXIT();
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, BACKWARD_ANGLES);
}

TEST_F(LoggerTest, testLogEntryExitDebug)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
#if defined (DEBUG) || defined (__DEBUG__)
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
#endif
    LOG_ENTRY_DBG();
#if defined (DEBUG) || defined (__DEBUG__)
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, FORWARD_ANGLES);
#endif
    LOG_EXIT_DBG();
#if defined (DEBUG) || defined (__DEBUG__)
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, BACKWARD_ANGLES);
#endif
}

TEST_F(LoggerTest, testLogEntryExitWithMsg)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_INFO);
    LOG_ENTRY("Entering now {} with LOG_TYPE as {:#08x} and log marker as {}", 
        std::string("testLogEntryExitWithMsg"), logType, FORWARD_ANGLES);
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, FORWARD_ANGLES);

    LOG_EXIT("Exiting {} with LOG_TYPE as {:#08x} and log marker as {}", 
        std::string("testLogEntryExitWithMsg"), logType, BACKWARD_ANGLES);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, BACKWARD_ANGLES);
}

TEST_F(LoggerTest, testLogEntryExitWithMsgDebugMode)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
#if defined (DEBUG) || defined (__DEBUG__)
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
#endif
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_INFO);
    LOG_ENTRY_DBG("Entering now {} with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogEntryExitWithMsg"), logType, FORWARD_ANGLES);
#if defined (DEBUG) || defined (__DEBUG__)
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, FORWARD_ANGLES);
#endif

    LOG_EXIT_DBG("Exiting {} with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogEntryExitWithMsg"), logType, BACKWARD_ANGLES);
#if defined (DEBUG) || defined (__DEBUG__)
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, BACKWARD_ANGLES);
#endif
}

TEST_F(LoggerTest, testLogWarning)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_WARN);
    LOG_WARN("Going to exit {} with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogWarning"), logType, FORWARD_ANGLE);
    testLoggedData(LOG_TYPE::LOG_WARN, __PRETTY_FUNCTION__, FORWARD_ANGLE);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
}

TEST_F(LoggerTest, testLogInfo)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_INFO);
    LOG_INFO("In {} with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogInfo"), logType, FORWARD_ANGLE);
    testLoggedData(LOG_TYPE::LOG_INFO, __PRETTY_FUNCTION__, FORWARD_ANGLE);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
}

TEST_F(LoggerTest, testLogError)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_ERR);
    LOG_ERR("No error to exit {} with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogInfo"), logType, FORWARD_ANGLE);
    testLoggedData(LOG_TYPE::LOG_ERR, __PRETTY_FUNCTION__, FORWARD_ANGLE);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
}

TEST_F(LoggerTest, testLogImp)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_IMP);
    LOG_IMP("It should be working for {} as well with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogImp"), logType, FORWARD_ANGLE);
    testLoggedData(LOG_TYPE::LOG_IMP, __PRETTY_FUNCTION__, FORWARD_ANGLE);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
}

// Item 8: runtime level filter. A filtered macro evaluates no arguments and writes nothing.
namespace
{
    // Restores "everything" on every exit path so no test leaks a level into the next
    struct LevelGuard
    {
        explicit LevelGuard(const LOG_TYPE level) { setLogLevel(level); }
        ~LevelGuard() { setLogLevel(LOG_TYPE::LOG_DEFAULT); }
    };
    int levelArgEvaluations = 0;
    int levelArg() { return ++levelArgEvaluations; }

    // Evaluations of each macro's argument at the given minimum level: {info, imp, warn, err}
    std::array<int, 4> evaluationsAt(const LOG_TYPE level)
    {
        LevelGuard guard(level);
        std::array<int, 4> out{};
        levelArgEvaluations = 0;
        LOG_INFO("v {}", levelArg());  out[0] = levelArgEvaluations; levelArgEvaluations = 0;
        LOG_IMP("v {}", levelArg());   out[1] = levelArgEvaluations; levelArgEvaluations = 0;
        LOG_WARN("v {}", levelArg());  out[2] = levelArgEvaluations; levelArgEvaluations = 0;
        LOG_ERR("v {}", levelArg());   out[3] = levelArgEvaluations;
        return out;
    }
}

TEST_F(LoggerTest, levelFilterSkipsArgumentEvaluationBelowTheMinimum)
{
    using A = std::array<int, 4>;
    EXPECT_EQ((A{1, 1, 1, 1}), evaluationsAt(LOG_TYPE::LOG_DEFAULT));   // default: everything
    EXPECT_EQ((A{1, 1, 1, 1}), evaluationsAt(LOG_TYPE::LOG_DBG));
    EXPECT_EQ((A{1, 1, 1, 1}), evaluationsAt(LOG_TYPE::LOG_INFO));
    EXPECT_EQ((A{0, 1, 1, 1}), evaluationsAt(LOG_TYPE::LOG_IMP));
    EXPECT_EQ((A{0, 0, 1, 1}), evaluationsAt(LOG_TYPE::LOG_WARN));
    EXPECT_EQ((A{0, 0, 0, 1}), evaluationsAt(LOG_TYPE::LOG_ERR));
    EXPECT_EQ((A{0, 0, 0, 0}), evaluationsAt(LOG_TYPE::LOG_FATAL));
}

// The remaining macros: nothing is evaluated at ERR; at the default level each argument is evaluated
// once (the _DBG variants only in a DEBUG build).
namespace
{
    std::vector<int> otherMacroEvaluations()
    {
        // order: LOG_DBG, LOG_ENTRY, LOG_EXIT, LOG_ENTRY_DBG, LOG_EXIT_DBG, LOG_LIST (list expression), LOG_LIST (format argument)
        std::vector<int> out;
        const auto one = [&](auto&& call) { levelArgEvaluations = 0; call(); out.push_back(levelArgEvaluations); };
        const auto list = [] { ++levelArgEvaluations; return std::vector<std::string>{"l"}; };
        one([] { LOG_DBG("v {}", levelArg()); });
        one([] { LOG_ENTRY("v {}", levelArg()); });
        one([] { LOG_EXIT("v {}", levelArg()); });
        one([] { LOG_ENTRY_DBG("v {}", levelArg()); });
        one([] { LOG_EXIT_DBG("v {}", levelArg()); });
        one([&] { LOG_LIST(list(), "h"); });
        one([] { LOG_LIST(std::vector<std::string>{"l"}, "h {}", levelArg()); });
        return out;
    }
}

TEST_F(LoggerTest, levelFilterSkipsEvaluationInEveryOtherMacro)
{
#if defined (DEBUG) || (__DEBUG__)
    constexpr int dbg = 1;
#else
    constexpr int dbg = 0;
#endif
    {
        LevelGuard guard(LOG_TYPE::LOG_DEFAULT);
        EXPECT_EQ((std::vector<int>{dbg, 1, 1, dbg, dbg, 1, 1}), otherMacroEvaluations());
    }
    LevelGuard guard(LOG_TYPE::LOG_ERR);
    EXPECT_EQ((std::vector<int>{0, 0, 0, 0, 0, 0, 0}), otherMacroEvaluations());
}

// A list whose header passes the filter must not lose it to a concurrent threshold change: header and
// items share one decision. Drive it with a flipping threshold and check every item has its header.
TEST_F(LoggerTest, filteredListNeverLeavesItemsWithoutTheirHeader)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    std::atomic<bool> stop{false};
    std::thread flipper([&] { while (!stop) { setLogLevel(LOG_TYPE::LOG_ERR); setLogLevel(LOG_TYPE::LOG_DEFAULT); } });
    for (int i = 0; i < 300; ++i)
        LOG_LIST(std::vector<std::string>{"flip-item-" + std::to_string(i)}, "flip-header-{}", i);
    stop = true;
    flipper.join();
    setLogLevel(LOG_TYPE::LOG_DEFAULT);
    const auto out = drainSinkOutput();
    for (int i = 0; i < 300; ++i)
    {
        const bool item = out.find("flip-item-" + std::to_string(i) + "\n") != std::string::npos
                       || out.find("flip-item-" + std::to_string(i) + "\r") != std::string::npos;
        const bool header = out.find("flip-header-" + std::to_string(i) + "\n") != std::string::npos;
        EXPECT_EQ(item, header) << "list " << i << ": item and header disagree";
    }
}

TEST_F(LoggerTest, levelFilterNeverFiltersFatalAndAssert)
{
    LevelGuard guard(LOG_TYPE::LOG_FATAL);
    EXPECT_TRUE(isLogEnabled(LOG_TYPE::LOG_FATAL));
    EXPECT_TRUE(isLogEnabled(LOG_TYPE::LOG_ASSERT));
    EXPECT_FALSE(isLogEnabled(LOG_TYPE::LOG_ERR));
    setLogLevel(LOG_TYPE::LOG_ASSERT);   // same rank as fatal
    EXPECT_TRUE(isLogEnabled(LOG_TYPE::LOG_FATAL));
    EXPECT_TRUE(isLogEnabled(LOG_TYPE::LOG_ASSERT));
}

TEST_F(LoggerTest, levelFilterControlsWhatIsWritten)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    {
        LevelGuard guard(LOG_TYPE::LOG_WARN);
        LOG_INFO("lvl-info-record");
        LOG_IMP("lvl-imp-record");
        LOG_WARN("lvl-warn-record");
        LOG_ERR("lvl-err-record");
        LOG_ENTRY("lvl-entry-record");
        LOG_LIST(std::vector<std::string>{"lvl-list-item"}, "lvl-list-header");
        const auto out = drainSinkOutput();
        EXPECT_EQ(std::string::npos, out.find("lvl-info-record"));
        EXPECT_EQ(std::string::npos, out.find("lvl-imp-record"));
        EXPECT_EQ(std::string::npos, out.find("lvl-entry-record"));
        EXPECT_EQ(std::string::npos, out.find("lvl-list-header"));
        EXPECT_EQ(std::string::npos, out.find("lvl-list-item")) << "a filtered list still wrote its items";
        EXPECT_NE(std::string::npos, out.find("lvl-warn-record"));
        EXPECT_NE(std::string::npos, out.find("lvl-err-record"));
    }
    LOG_INFO("lvl-after-reset");   // back to everything
    EXPECT_NE(std::string::npos, drainSinkOutput().find("lvl-after-reset"));
}

// The helpers themselves (called without the macros) honour the level too.
TEST_F(LoggerTest, levelFilterAppliesToDirectHelperCalls)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    LevelGuard guard(LOG_TYPE::LOG_ERR);
    log_info(__FILE__, __PRETTY_FUNCTION__, __LINE__, "direct-info-record");
    log_err(__FILE__, __PRETTY_FUNCTION__, __LINE__, "direct-err-record");
    log_list(__FILE__, __PRETTY_FUNCTION__, __LINE__, std::vector<std::string>{"direct-list-item"}, "direct-list-header");
    const auto out = drainSinkOutput();
    EXPECT_EQ(std::string::npos, out.find("direct-list-item"));
    EXPECT_EQ(std::string::npos, out.find("direct-list-header"));
    EXPECT_EQ(std::string::npos, out.find("direct-info-record"));
    EXPECT_NE(std::string::npos, out.find("direct-err-record"));
}

// Concurrent level changes and logging must be race free (TSan runs this in CI).
TEST_F(LoggerTest, levelFilterIsThreadSafe)
{
    std::atomic<bool> stop{false};
    std::thread flipper([&] { while (!stop) { setLogLevel(LOG_TYPE::LOG_ERR); setLogLevel(LOG_TYPE::LOG_DEFAULT); } });
    std::vector<std::thread> loggers;
    for (int t = 0; t < 3; ++t)
        loggers.emplace_back([] { for (int i = 0; i < 300; ++i) { (void)isLogEnabled(LOG_TYPE::LOG_INFO); } });
    for (auto& l : loggers)
        l.join();
    stop = true;
    flipper.join();
    setLogLevel(LOG_TYPE::LOG_DEFAULT);
    SUCCEED();
}

// Item 4: without DEBUG the arguments of the debug macros are never evaluated; with DEBUG they are.
namespace
{
    int dbgArgEvaluations = 0;
    int countedArg() { return ++dbgArgEvaluations; }
}

TEST_F(LoggerTest, debugMacroArgumentsAreEvaluatedOnlyInDebugBuilds)
{
    dbgArgEvaluations = 0;
    LOG_DBG("value {}", countedArg());
    LOG_ENTRY_DBG("value {}", countedArg());
    LOG_EXIT_DBG("value {}", countedArg());
#if defined (DEBUG) || (__DEBUG__)
    EXPECT_EQ(3, dbgArgEvaluations);
#else
    EXPECT_EQ(0, dbgArgEvaluations) << "debug macro arguments were evaluated in a non-DEBUG build";
#endif
}

TEST_F(LoggerTest, testLogDbg)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
#if defined (DEBUG) || defined (__DEBUG__)
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
    auto logType = static_cast<std::underlying_type_t<LOG_TYPE>>(LOG_TYPE::LOG_DBG);
    LOG_DBG("It should be working for {} in debug mode as well with LOG_TYPE as {:#08x} and log marker as {}",
        std::string("testLogDbg"), logType, FORWARD_ANGLE);
    testLoggedData(LOG_TYPE::LOG_DBG, __PRETTY_FUNCTION__, FORWARD_ANGLE);
    std::cout << std::endl; // Put a line break so that the printed log msg can be seen clearly
#endif
}

/**
 * @brief The objective of these test features
 * is to test and polish the class name and
 * function name in the actual log message.
 * We need to look at the console or file
 * (console option is quick and better) to
 * check how the class and function names
 * are been populated in the log message
 * and trim/polish them accordingly.
 */
TEST_F(LoggerTest, testDiffFuncSignatures)
{
    EXPECT_NE(0, *funcReturningPointer(10, 10));
    EXPECT_NE(0, *funcReturnIntUniquePtr(10, 10));
    EXPECT_FALSE(funcReturnUniquePtr()->empty());
    {
        auto lamdaFunc = [](const std::string& val1, const std::string& val2)
        {
            LOG_ENTRY();
            if (val1.empty() && val2.empty())
            {
                LOG_INFO("Both the incoming string are empty");
            }
            else
            {
                LOG_INFO("Combined string results of the incoming strings {} and {} is {}", 
                    val1, val2, std::string(val1 + val2));
            }
            LOG_EXIT();
            return 0;
        };
        EXPECT_EQ(0, lamdaFunc("Testing ", "function signature"));
    }
}

TEST_F(LoggerTest, testTemplatedSubmitFunc)
{
    auto val1 = 10;
    auto val2 = 1000;
    auto result = submit(funcReturningPointer, val1, val2);
    EXPECT_EQ(val1 * val2, *(std::any_cast<int*>(result)));
}

TEST_F(LoggerTest, testFunctorSubmit)
{
    int* (*functor)(const int val1, const int val2);
    functor = &funcReturningPointer;
    auto val1 = 10;
    auto val2 = 1000;
    auto result = submit(functor, val1, val2);
    EXPECT_EQ(val1 * val2, *(std::any_cast<int*>(result)));
}

TEST_F(LoggerTest, testForStdFunctionObject)
{
    std::function<int* (const int val1, const int val2)> functor = funcReturningPointer;
    auto val1 = 10;
    auto val2 = 1000;
    auto result = submit(functor, val1, val2);
    EXPECT_EQ(val1 * val2, *(std::any_cast<int*>(result)));
}

// Regression: unknown/empty inputs dereferenced cend() (UB). Documented fallbacks are LOG_DEFAULT / "".
TEST(LoggerConversionTest, unknownLogTypeFallsBackSafely)
{
    EXPECT_EQ(LOG_TYPE::LOG_DEFAULT, Logger::convertStringToLogTypeEnum(""));
    EXPECT_EQ(LOG_TYPE::LOG_DEFAULT, Logger::convertStringToLogTypeEnum("NOT_A_TYPE"));
    EXPECT_EQ(LOG_TYPE::LOG_FATAL, Logger::convertStringToLogTypeEnum("FATAL"));
    EXPECT_EQ(std::string(), Logger::covertLogTypeEnumToString(static_cast<LOG_TYPE>(-1)));
    EXPECT_EQ(std::string("FATAL"), Logger::covertLogTypeEnumToString(LOG_TYPE::LOG_FATAL));
}

// Regression: a string_view slice was looked up as a C string, so bytes past the view leaked into the key.
TEST(LoggerConversionTest, lookupHonorsStringViewLength)
{
    const std::string backing = "FATALXYZ";
    EXPECT_EQ(LOG_TYPE::LOG_FATAL, Logger::convertStringToLogTypeEnum(std::string_view(backing).substr(0, 5)));
    const char raw[5] = {'F', 'A', 'T', 'A', 'L'};   // deliberately not null-terminated
    EXPECT_EQ(LOG_TYPE::LOG_FATAL, Logger::convertStringToLogTypeEnum(std::string_view(raw, sizeof(raw))));
}

// Regression: log() forwarded rvalues into std::make_format_args, which libstdc++ rejects at compile time.
TEST(LoggerConversionTest, logAcceptsRvalueArguments)
{
    Logger logger("%Y");
    logger.log("{} {}", 42, std::string("rvalue"));
    EXPECT_NE(std::string::npos, logger.getLogStream().str().find("42 rvalue"));
}

const void* logHelperLoggerAddressFromSecondTU();
const void* logHelperMutexAddressFromSecondTU();
const void* logHelperOpsAddressFromSecondTU();

// Regression: raceMtx/loggerObj were per-TU statics while inline templates using them could be
// merged across TUs, so a caller could lock one TU's mutex and format with another TU's logger.
TEST(LoggerSharedStateTest, loggingStateIsSharedAcrossTranslationUnits)
{
    EXPECT_EQ(static_cast<const void*>(&logger::loggerObj), logHelperLoggerAddressFromSecondTU());
    EXPECT_EQ(static_cast<const void*>(&logger::raceMtx), logHelperMutexAddressFromSecondTU());
    EXPECT_EQ(static_cast<const void*>(&logger::loggingOps), logHelperOpsAddressFromSecondTU());
}

// Regression: a malformed runtime format string threw std::format_error out of the logging API.
TEST(LoggerConversionTest, malformedFormatDoesNotThrow)
{
    Logger logger("%Y");
    EXPECT_NO_THROW(logger.log("broken {", 1));
    EXPECT_NE(std::string::npos, logger.getLogStream().str().find("format error"));
}

// Regression: the malformed-format fallback went through quote stripping, so a JSON-style format
// lost both the raw text and the diagnostic.
TEST(LoggerConversionTest, malformedQuotedFormatKeptVerbatim)
{
    Logger logger("%Y");
    EXPECT_NO_THROW(logger.log(R"({"event": {})", 1));
    const auto out = logger.getLogStream().str();
    EXPECT_NE(std::string::npos, out.find(R"({"event": {})")) << out;
    EXPECT_NE(std::string::npos, out.find("[format error:")) << out;
}


// Regression: formatting state was shared, so a nested log call from a custom formatter
// overwrote the outer record's prefix and body.
TEST_F(LoggerTest, nestedLogCallKeepsOuterRecordIntact)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    (void)drainSinkOutput();
    LOG_INFO("OUTER-BODY {}", NestedLogger{7});
    std::istringstream lines(drainSinkOutput());
    std::vector<std::string> recs;
    for (std::string l; std::getline(lines, l);)
        if (!l.empty())
            recs.push_back(l);
    ASSERT_EQ(2u, recs.size());
    EXPECT_NE(std::string::npos, recs[0].find("INNER-BODY 7"));
    EXPECT_EQ(std::string::npos, recs[0].find("OUTER-BODY"));
    EXPECT_NE(std::string::npos, recs[1].find("OUTER-BODY 7"));
    EXPECT_EQ(std::string::npos, recs[1].find("INNER-BODY"));
    EXPECT_NE(std::string::npos, recs[1].find("nestedLogCallKeepsOuterRecordIntact"));
}

// Regression: a worker's thread-local destructor may log after other thread-locals are gone.
TEST_F(LoggerTest, logFromThreadLocalDestructorOnWorker)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    (void)drainSinkOutput();
    std::thread worker([]
    {
        thread_local LogsOnDestroy first;  // initialized before the worker's first log call
        (void)first;
        LOG_INFO("worker body");
    });
    worker.join();
    const auto out = drainSinkOutput();
    EXPECT_NE(std::string::npos, out.find("worker body"));
    EXPECT_NE(std::string::npos, out.find("DTOR-BODY"));
}


// LOG-02: caller text must not forge records, truncate at NUL, or reach the sink with raw escapes.
TEST(LoggerEscapeTest, escapeControlCharsMapsEveryUnsafeByte)
{
    EXPECT_EQ("a\\nb", Logger::escapeControlChars("a\nb"));
    EXPECT_EQ("a\\rb", Logger::escapeControlChars("a\rb"));
    EXPECT_EQ("a\\x00b", Logger::escapeControlChars(std::string_view("a\0b", 3)));
    EXPECT_EQ("\\x1b[31m", Logger::escapeControlChars("\x1b[31m"));
    EXPECT_EQ("\\x7f", Logger::escapeControlChars("\x7f"));
    EXPECT_EQ("a\tb", Logger::escapeControlChars("a\tb"));                 // TAB stays
    EXPECT_EQ("h\xc3\xa9llo", Logger::escapeControlChars("h\xc3\xa9llo"));  // UTF-8 stays
    EXPECT_EQ("plain text", Logger::escapeControlChars("plain text"));
    EXPECT_EQ("", Logger::escapeControlChars(""));
}

TEST_F(LoggerTest, forgedNewlineStaysOnOneLine)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    (void)drainSinkOutput();
    LOG_INFO("{}", std::string("user=bob\n|20991231_235959|ERR> [ : fake] FORGED RECORD"));
    const auto out = drainSinkOutput();
    EXPECT_EQ(1, std::count(out.begin(), out.end(), '\n'));   // only the sink's own line end
    EXPECT_NE(std::string::npos, out.find("user=bob\\n|20991231"));
}

TEST_F(LoggerTest, embeddedNulAndEscapeAreNotLostOrRaw)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    (void)drainSinkOutput();
    LOG_INFO("{}", std::string("before\0after\x1b[31mred", 20));
    const auto out = drainSinkOutput();
    EXPECT_NE(std::string::npos, out.find("before\\x00after\\x1b[31mred"));
    EXPECT_EQ(std::string::npos, out.find('\x1b'));
}

TEST_F(LoggerTest, markerWithControlCharsStaysOnOneLine)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    (void)drainSinkOutput();
    logger::logMsg("f.cpp", "void f()", "M\nFORGED\x1b", 7, std::this_thread::get_id(), LOG_TYPE::LOG_INFO, "body");
    const auto out = drainSinkOutput();
    EXPECT_EQ(1, std::count(out.begin(), out.end(), '\n'));
    EXPECT_EQ(std::string::npos, out.find('\x1b'));
    EXPECT_NE(std::string::npos, out.find("M\\nFORGED\\x1b"));
}

TEST(LoggerEscapeTest, malformedFormatTextIsEscaped)
{
    Logger logger("%Y");
    EXPECT_NO_THROW(logger.log("bad\n\x1b{", 1));
    const auto out = logger.getLogStream().str();
    EXPECT_EQ(std::string::npos, out.find('\n')) << out;
    EXPECT_EQ(std::string::npos, out.find('\x1b')) << out;
    EXPECT_NE(std::string::npos, out.find("bad\\n\\x1b{")) << out;
    EXPECT_NE(std::string::npos, out.find("[format error:")) << out;
}

TEST_F(LoggerTest, logListItemsAreEscaped)
{
    SKIP_IF_FILE_SINK();
    SinkCapture capture;
    (void)drainSinkOutput();
    std::vector<std::string> items{"ok", "evil\nSECOND LINE"};
    LOG_LIST(items, "items {}", items.size());
    const auto out = drainSinkOutput();
    EXPECT_NE(std::string::npos, out.find("evil\\nSECOND LINE"));
    EXPECT_EQ(std::string::npos, out.find("\nSECOND LINE"));
}
