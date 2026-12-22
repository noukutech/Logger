# Logger (C++)

A lightweight, efficient, and easy-to-use logging utility library for C++ projects, developed on C++-20. This logger aims to provide essential logging features with minimal dependencies and overhead, suitable for both small and large scale applications.

## Table of Contents

- [Overview](#overview)
- [Features](#features)
- [Installation](#installation)
- [Configuration](#configuration)
- [Usage](#usages)
- [Tests](#tests)
- [Documentation](#documentation)
- [Extension](#extension)
- [Bonus](#bonus)
- [Contributing](#contributing)
- [License](#license)
- [Contact](#contact)

## Overview

This Logger library offers simple logging capabilities, including multiple log levels, formatted output, and timestamping. It is designed to be lightweight, performant, and straightforward to integrate into any C++ project (min version C++-20) without complicated setup or heavy dependencies. Supported platforms (64-bit only): macOS (arm64, x86_64), Linux (x86_64, arm64) and Windows (x86_64, via MinGW-w64 under MSYS2 UCRT64; static libraries only; MSVC and DLL builds are not supported).

## Features

- Multiple log severity levels: ENTRY, EXIT, DEBUG, INFO, WARN, ERROR, ASSERT, FATAL.
- Timestamped logs with configurable time formats.
- Support for console output and file output (either one at a time).
- Customizable log message format.
- Thread-safe logging to prevent message interleaving in multithreaded applications.
- Minimal dependencies — uses only the C++ standard library (`std::format` for formatting).
- Simple APIs for quick logging.
- Configurable log message format.
- Easy to integrate with existing projects.
- Supports both static and shared library builds.
- In addition you also get a Clock class to get the current time in various formats along with a Timer to measure elapsed time. (optional)
- A FileOps class to handle file operations like reading, writing and many more. (optional)
- A ConsoleOps class to handle logging msgs to console directly. (optional)
- Unit tests using Google Test framework to ensure reliability.

```log
|20250825_155051| 0x16bd8f000| ProducerConsumer.cpp|   31|INF<< [Producer : produce] 
|20250825_155051| 0x16be1b000| ProducerConsumer.cpp|   28|INF>  [Producer : produce] Producer[13] produces data[5] while running in thread 0x16be1b000
|20250825_155051| 0x16be1b000| ProducerConsumer.cpp|   31|INF<< [Producer : produce] 
|20250825_155051| 0x16bea7000| ProducerConsumer.cpp|   28|INF>  [Producer : produce] Producer[14] produces data[64] while running in thread 0x16bea7000
|20250825_155051| 0x16bea7000| ProducerConsumer.cpp|   31|INF<< [Producer : produce] 
|20250825_155051| 0x16bf33000| ProducerConsumer.cpp|   50|INF>  [Consumer : consume] Consumer[1] consumes data[86] while running in thread 0x16bf33000
|20250825_155051| 0x16bfbf000| ProducerConsumer.cpp|   50|INF>  [Consumer : consume] Consumer[2] consumes data[66] while running in thread 0x16bfbf000
|20250825_155051| 0x16c04b000| ProducerConsumer.cpp|   50|INF>  [Consumer : consume] Consumer[3] consumes data[7] while running in thread 0x16c04b000
|20250825_155051| 0x16c0d7000| ProducerConsumer.cpp|   50|INF>  [Consumer : consume] Consumer[4] consumes data[46] while running in thread 0x16c0d7000
|20250825_155051| 0x16c163000| ProducerConsumer.cpp|   50|INF>  [Consumer : consume] Consumer[5] consumes data[59] while running in thread 0x16c163000
|20250825_155051| 0x16b817000| ProducerConsumer.cpp|   28|INF>  [Producer : produce] Producer[2] produces data[27] while running in thread 0x16b817000
```

**Column details:**

| Field            | Description                                               |
|------------------|-----------------------------------------------------------|
| Date Time        | Timestamp when the log entry was generated (e.g., `20250713_180700`) |
| Thread ID        | ID of the thread that produced the log (e.g., `140332865914560`) |
| File Name        | Source file where the log was generated (e.g., `src/ProducerConsumer.cpp`) |
| Line Number      | Line number in the source file that issued the log (e.g., `28`) |
| Log Level        | Severity or level of the log (e.g., `INF/ERR/WARN/FATAL`)               |
| Log Marker       | Additional marker or tag related to log context (e.g., `>>` indicates function/code block entry, `<<` indicates exit, `>` indicates msg) |
| Class & Method   | Class name and method/function name generating the log (e.g., `Producer : produce`) |
| Message          | User-defined log message content                            |

## Installation

### Prerequisits

- A C++20 compiler and standard library with `<format>` support: GCC 13+ (libstdc++ 13+), or Clang with a `<format>`-capable library (libc++ 17+, or libstdc++ 13+). Tested: Apple clang 21 (libc++), GCC 14 and Clang 18 on Ubuntu 24.04 (libstdc++ 14), and MSYS2 UCRT64 GCC/Clang on Windows
- CMake 3.20+ and a build tool (Make or Ninja); the compiler is chosen with `-DCMAKE_CXX_COMPILER=...` or `CXX`
- On macOS with Homebrew, add `-DCMAKE_PREFIX_PATH=$(brew --prefix)` if CMake does not find Homebrew's `googletest`
- On Windows, build inside an MSYS2 UCRT64 shell with `mingw-w64-ucrt-x86_64-cmake`, `mingw-w64-ucrt-x86_64-ninja`, `mingw-w64-ucrt-x86_64-gcc` (or `-clang`) and `mingw-w64-ucrt-x86_64-gtest` installed, and configure with `-G Ninja`
- Google Test framework for running tests (optional, but recommended)

Clone the repository:

```bash
git clone https://github.com/noukutech/Logger.git
cd Logger
```

### Build and install with CMake

CMake (3.20+) is the only supported build. No `sudo`, no `PATH` or other environment variables are needed. The old `makefile`, `buildNinstall.sh` and `scripts/install_lib.sh` were removed; use the options below instead.

```bash
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release   # add -DBUILD_SHARED_LIBS=ON for a shared library
cmake --build build-cmake
cmake --install build-cmake --prefix "$HOME/logger"    # any directory; it can be moved afterwards
```

Use it from a CMake project (headers keep the `<logger/...>` spelling):

```cmake
find_package(Logger CONFIG REQUIRED)                   # add -DCMAKE_PREFIX_PATH=$HOME/logger if not in a system prefix
target_link_libraries(app PRIVATE Logger::logger)
# Debug logging (LOG_DBG, LOG_ENTRY_DBG) follows the DEBUG macro of *your* target:
target_compile_definitions(app PRIVATE $<$<CONFIG:Debug>:DEBUG>)
```

Or with `add_subdirectory(Logger)` / FetchContent, or without CMake via pkg-config (Release installs only):

```bash
export PKG_CONFIG_PATH="$HOME/logger/lib/pkgconfig"
c++ app.cpp $(pkg-config --cflags --libs --static logger)   # one-liner needs a prefix without spaces or quotes; pkg-config cannot express a quote in a path
# paths with spaces: split the output with xargs instead of the shell (as packaging/run.sh does); paths with quotes: use the CMake route
# shared build: also add -Wl,-rpath,"$HOME/logger/lib" at link time, or set LD_LIBRARY_PATH (DYLD_LIBRARY_PATH on macOS) when running
```

File logging is chosen at build time. If `LOGGER_FILE_SIZE` is not set the maximum log file size is 1,024,000 bytes; the removed `buildNinstall.sh` defaulted to `10MB`, so pass `-DLOGGER_FILE_SIZE=10MB` to keep that rotation threshold: `-DLOGGER_FILE_LOGGING=ON -DLOGGER_LOG_FILE_NAME=app -DLOGGER_LOG_FILE_PATH=/var/log/app -DLOGGER_FILE_SIZE=10MB -DLOGGER_LOG_FILE_EXTN=log`.

Rotated files are kept forever by default, beside the log file, so sustained logging eventually fills the disk. Set `-DLOGGER_MAX_ARCHIVES=N` (or call `FileOps::setMaxArchives(N)`) to keep only the newest `N` rotated files. With a cap, rotated files are moved into a directory named after the log file plus `.archive` (for example `app.log.archive`) next to it. It is created on first rotation with mode `0750`, opened without following symlinks and used through that handle for moving and deleting, and is refused if it is a symlink or file, is owned by another user, or is writable by group or others (on POSIX) and after each rotation the oldest there are deleted. Only files in that directory named exactly like a rotation result (`<name>_<DDMMYYYY>_<HHMMSS>[_<n>]<extension>`) are ever deleted, so the active file and every other file in the log directory, including other sinks' logs, are out of reach; a symlink with such a name is removed itself, never followed. Retention follows the local timestamp in the file name (then `_<n>`), not the modification time, so a backward clock adjustment (for example the hour after a daylight-saving fall-back) can make a newly rotated archive be pruned before an older one. Unset or `0` keeps everything beside the log file, as before. Archives created without a cap stay where they are when a cap is turned on later and are not pruned. Separately, at most 1024 recorded write failures are stored in memory; further ones are counted and the count is written to `LoggingExceptionsList.txt`.

On POSIX systems the log file and the exception file (`LoggingExceptionsList.txt`, in the current directory) are opened without following a symlink at the final path component, only if they are regular files, and are created with mode `0640` (subject to the umask). A planted symlink at the log path is refused instead of redirecting records into its target; if the configured log path is refused at startup the logger falls back to console output. Limits: only the final path component is checked (a symlinked parent directory is still followed, and a hard link to another file is not detected); file size for rotation is read through a symlink, so an over-threshold symlink target makes the logger rotate the symlink itself to an archive name (the target is never written). On Windows (MinGW) there is no symlink protection and the default file mode applies.

**Packages** (run in the build directory after a Release build; `cpack` has no `sudo` step):

| Command | Result |
|---|---|
| `cpack -G TGZ` / `cpack -G ZIP` (Release builds only; a Debug `cpack` is refused) | Relocatable archive. Extract anywhere and set `CMAKE_PREFIX_PATH` to it. An archive cannot run code on extraction, so there is no auto-install step. |
| `cmake --build build-cmake --target source_archive` | Source archive of the files tracked by git at `HEAD` (never untracked local files); builds on any platform with CMake and a C++20 compiler. |
| Configure with `-DLOGGER_NATIVE_PACKAGE=ON -DCMAKE_INSTALL_PREFIX=/usr` (static, Release; on Debian/Ubuntu or Fedora/RHEL), then `cpack` | `logger-dev_*.deb` or `logger-devel-*.rpm`: `apt install ./logger-dev_*.deb` / `dnf install ./logger-devel-*.rpm`. Build on the target distribution; the package records the compiler used. |

Limits: prebuilt binaries are tied to the OS, architecture and compiler/standard library they were built with. Windows is supported with MinGW-w64 and static libraries only (no MSVC, no DLL). With MinGW GCC 16+ the library is built at `-O2` for MinSizeRel, because `-Os` objects did not link there.

## Configuration

You can configure the logger by modifying the `Logger.hpp` file or by passing configuration options during build and installation. The logger supports various configuration options such as cconsole logging/file logging, log file name (if file logging is enabled), max log file size, msg format, and more.

The options are the `LOGGER_*` CMake cache variables (`LOGGER_FILE_LOGGING`, `LOGGER_LOG_FILE_NAME`, `LOGGER_LOG_FILE_PATH`, `LOGGER_FILE_SIZE`, `LOGGER_MAX_ARCHIVES`, `LOGGER_MAX_QUEUE_BYTES`, `LOGGER_MAX_RECORD_BYTES`, `LOGGER_OVERFLOW_POLICY`, `LOGGER_LOG_FILE_EXTN`, `LOGGER_BUILD_TESTS`, `LOGGER_WARNINGS_AS_ERRORS`); see "Build and install with CMake" above or run `cmake -LH` in a build directory.

## Usages

To use the Logger in your C++ project, follow these steps:

1. Include the header file in your source code:

```cpp
#include <logger/LOGGER_MACROS.hpp>
```

1. Use the logger macros to log messages at different levels in your code. For example:

```cpp
#include <logger/LOGGER_MACROS.hpp>

using namespace logger;   // the macros call logger:: helpers unqualified

void Consumer::consume()
{
    LOG_ENTRY();
    std::unique_lock<std::mutex> lock(m_mtx);
    m_cv.wait(lock, [this]{ return !m_dataQueue.empty() || m_isDataReady; });
    if (m_dataQueue.empty())   // woken because production finished, nothing left to consume
    {
        LOG_EXIT();
        return;
    }
    m_consumedDataQ.emplace(m_dataQueue.front());
    m_dataQueue.pop();
    std::ostringstream oss;
    oss << std::endl << "Consumer[" << getID() << "] ";
    oss << "consumes data[" << m_consumedDataQ.front() << "] ";
    oss << "while running in thread " << std::this_thread::get_id() << "\n" << std::endl;
    LOG_INFO(oss.str());
    m_consumedDataQ.pop();
    lock.unlock();
    m_cv.notify_all();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    LOG_EXIT();
}
```

or

```cpp
TEST_F(LoggerTest, testLogEntryExitWithMsg)
{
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
```

### Bounding memory: queue size, record length, overflow policy

Records wait in an in-memory queue until the writer thread takes them. By default that queue and the record length are unbounded, as before. To bound them, set `-DLOGGER_MAX_QUEUE_BYTES=4MB` (bytes waiting for the writer), `-DLOGGER_MAX_RECORD_BYTES=8192` (longer formatted records are cut at a UTF-8 boundary and end in `...[truncated]`; the limit covers the whole record, header included) and `-DLOGGER_OVERFLOW_POLICY=drop|block`, or call `loggingOps.setQueueLimits({maxQueuedBytes, maxRecordBytes, policy})` at run time.

- `drop` (default): when a record does not fit it is discarded and counted (`getDroppedRecordCount()`) and the total is written to `LoggingExceptionsList.txt`. The queue call itself never waits, but see the note below on the built-in sinks.
- `block`: the caller waits until the writer has drained the queue. A blocked caller holds the logging lock, so every other thread waits behind it, and a log call made from inside a sink's own writer cannot make progress; use it when losing a record is worse than stalling.

A record larger than the whole queue bound can never fit, so it is dropped and counted at once under either policy. A record with no whole UTF-8 character inside the record limit is dropped and counted too, and a record limit shorter than the marker cuts without it. The record limit also applies to the sink write of `LOG_FATAL` and `LOG_ASSERT` records; if that write fails, the stderr copy is the full, uncapped record. **Built-in sinks:** `ConsoleOps` flushes after every record and `FileOps` flushes before queueing whenever the file already exists, so a slow output already holds the calling thread whichever policy is set; the queue bound and `drop`/`block` matter for burst writers that do not flush (custom `LoggingOps` sinks and `push()` callers). The bound covers the queue only: the batch the writer is currently writing is extra, and each record is still a separate allocation (a preallocated ring is not implemented). A record longer than 4096 bytes is still written as one line per 4096-byte chunk unless `LOGGER_MAX_RECORD_BYTES` cuts it first.

### Runtime level filter

By default every record is written. Call `logger::setLogLevel(LOG_TYPE::LOG_WARN)` (any thread, any time) to write only records of that severity or higher. Severity, lowest first: `LOG_DBG`, `LOG_INFO`, `LOG_IMP`, `LOG_WARN`, `LOG_ERR`, then `LOG_FATAL` and `LOG_ASSERT`, which are never filtered. `LOG_ENTRY`, `LOG_EXIT` and `LOG_LIST` count as `LOG_INFO`. `setLogLevel(LOG_TYPE::LOG_DEFAULT)` writes everything again. The logging macros test the level with one relaxed atomic load before evaluating any argument, so a filtered `LOG_INFO("{}", expensive())` does not call `expensive()`. The level is process wide (stored in the library, so modules built with hidden symbol visibility still share it) and is not set by the build; `LOG_DBG` stays additionally compiled out without `DEBUG`.

### Timestamp cache

Each thread keeps the last formatted local timestamp and reuses it while the local calendar fields (year, month, day, hour, minute, second) are unchanged. `localtime_r` still runs on every call, so a `tzset()` or `TZ` change shows at once; the cache only saves the `strftime` call. It applies only to formats made of numeric conversions (`%Y %y %m %d %H %M %S %j %e %F %T`); any other conversion, such as a month or weekday name that depends on the locale, is formatted on every call. There is nothing to configure. The gain has not been measured since the cache was keyed on calendar fields.

## Tests

The library has numerous unit tests that use the `Google Test` framework. Build and run them with CMake:

```bash
cmake -S . -B build-test -DCMAKE_BUILD_TYPE=Debug -DLOGGER_BUILD_TESTS=ON   # Debug defines DEBUG, which several tests need
cmake --build build-test
./build-test/logger_tests --gtest_shuffle --gtest_repeat=3
ctest --test-dir build-test --output-on-failure
```

- `--gtest_shuffle` Shuffles the test cases in each iteration (optional)
- `--gtest_repeat=3` Repeats the test cases at least 3 times (optional)

Sanitizer builds: pass the flags through `CMAKE_CXX_FLAGS` and use a separate build directory per variant:

```bash
cmake -S . -B build/tsan -DCMAKE_BUILD_TYPE=Debug -DLOGGER_BUILD_TESTS=ON -DCMAKE_CXX_FLAGS="-fsanitize=thread"
cmake --build build/tsan
./build/tsan/logger_tests --gtest_shuffle --gtest_repeat=5
```

`tests/fatal_flush_check.sh [compiler]` (run from the repo root) builds small file-logging programs and checks that `LOG_FATAL`/`LOG_ASSERT` records reach the log file before the process aborts or exits. The gtest death tests cannot observe this because they log to the console.

CI (`.github/workflows/ci.yml`) runs the suite on Linux (gcc/clang, ASan+LSan, TSan, shared), macOS (arm64 and Intel, ASan, TSan) and Windows (MinGW-w64 gcc/clang).

![Test cases run](docs/TestCases.png)

## Documentation

For detailed documentation on the Logger library, including API references, configuration options, and examples, please generate the documentation using Doxygen. You can find the Doxygen configuration file in the root directory of the project.
To generate the documentation, run the following command:

```bash
doxygen Doxyfile
```

The generated `.html` files will be under `docs` folder which also contains a rudimentary class diagram of this library for a quick look.

## Extension

If you want different level/style of logging you can easily extend the code by deriving your own classes from FileOps and/or ConsoleOps.
All the important methods are virtual in nature so that can be easily extended.

> **Upgrading to 0.2:** the element type of the sink queue (`BufferQ`, used by the virtual
> `writeToOutStreamObject`) changed from a fixed 4 KiB array to `std::string`. Any class that
> overrides `writeToOutStreamObject` must read each element with `c_str()` (a chunk still ends at its
> first `'\0'`). **Upgrading from an earlier, unversioned build requires rebuilding and relinking every
> consumer and every custom sink against the matching headers before running it with 0.2.** The CMake
> build gives the shared library a `0.2` soname, which protects consumers linked against 0.2 from a later
> incompatible library; it does not protect binaries linked against an earlier build, which may still
> resolve the unversioned `liblogger.so`. Do not mix old and new headers or binaries.

## Bonus

Apprat from easy to use logging macros this library also provides three handy classes namely

1. FileOps - For common/standard file related operations like creating a new file, writing it, deleting a file, ammending and many more.
To know how to use that class you can have a look into `FileOpsTest.cpp` under the `test` folder. For example:

```cpp
TEST_F(FileOpsTests, testReadWrite)
{
    std::uintmax_t maxFileSize = 1024 * 1000;
    std::uintmax_t maxTextSize = 255;
    auto fileName = generateRandomFileName();
    FileOps file(maxFileSize, fileName);
    auto text = generateRandomText(maxTextSize);
    file.write(text);
    ASSERT_TRUE(file.fileExists());
    EXPECT_FALSE(file.isEmpty());
    file.readFile();
    auto fileContents = file.getFileContent();
    ASSERT_FALSE(fileContents.empty());
    auto data = fileContents.front();
    EXPECT_EQ(text, data);
    ASSERT_TRUE(file.deleteFile());
}
```

2. ConsoleOps - For writing data into standard console. For example

```cpp
TEST_F(ConsoleOpsTest, testWriteToConsole)
{
    std::uintmax_t maxTextSize = 255;
    auto text = generateRandomText(maxTextSize);
    ConsoleOpsTestClass testObj;
    testObj.setTestingModeOn();
    testObj.write(text);
    auto& result = testObj.getTestStringStreamFromConsole();
    text += "\n";   // A new line character as the outstream object will have one as well
    EXPECT_EQ(text, result.str());
    testObj.setTestingModeOff();
}
```

3. Clock - A utility to perform various clock related ops like getting cuurent local time, GMT time, day of the week etc. For examples:

```cpp
{
    std::string format = "%Y-%m-%d %H:%M:%S";
    auto expLocalTimeStr = clock.getLocalTimeStr(format);
    auto localTime = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    EXPECT_STREQ(expLocalTimeStr.c_str(), formattedLocalTime(format, &localTime).c_str());
}

TEST_F(ClockTests, testGetDayOfWeek)
{
    auto expDayOfWeek = clock.getDayOfWeek();
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    auto localTime = std::localtime(&now);
    std::ostringstream oss;
    oss << std::put_time(localTime, "%A");
    EXPECT_STREQ(expDayOfWeek.c_str(), oss.str().c_str());
}
```

## Contributing

Contributions, issues, and feature requests are welcome! Please follow these steps:

1. Fork this repository.
2. Create a feature branch (`git checkout -b feature-name`).
3. Commit your changes (`git commit -m "Add feature"`).
4. Push to the branch (`git push origin feature-name`).
5. Open a pull request.

Please ensure your code follows consistent style and includes tests where applicable.

> **NOTE:** If you are adding new code then back it by respective test case/s and make sure it doesn't break the existing ones.

## License

This project is licensed under the MIT License - see the [LICENSE](LICENSE) file for details.

## Contact

Maintainer: Nouku Technologies
GitHub: [noukutech](https://github.com/noukutech)

---

*Efficient C++ logging made simple. Feel free to open issues for bugs or feature requests.*
