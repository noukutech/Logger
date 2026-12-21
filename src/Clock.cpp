/**
 * File: Clock.cpp
 * Brief: Implementation of the Clock class for time measurement and formatting.
 * 
 * This file contains the implementation of the Clock class, which provides
 * functionalities for measuring elapsed time, getting the current time in
 * various formats, and retrieving specific components of the current time.
 * 
 * Copyright (c) 2025 Nouku Technologies
 * 
 * @license MIT License
 * 
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 * 
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "Clock.hpp"

#include <iomanip>
#include <array>
#include <cstring>
#include <ctime>

using namespace logger;

namespace
{
    // std::localtime/std::gmtime share one static buffer and race across threads; use the reentrant forms
    std::tm toLocalTm(const std::time_t timeT) noexcept
    {
        std::tm tmVal{};
#if defined(_WIN32)
        localtime_s(&tmVal, &timeT);
#else
        localtime_r(&timeT, &tmVal);
#endif
        return tmVal;
    }

    std::tm toGmtTm(const std::time_t timeT) noexcept
    {
        std::tm tmVal{};
#if defined(_WIN32)
        gmtime_s(&tmVal, &timeT);
#else
        gmtime_r(&timeT, &tmVal);
#endif
        return tmVal;
    }

    // True when every conversion in `format` prints digits only, so the text depends on the time and nothing else
    bool isNumericOnlyFormat(const std::string_view format)
    {
        constexpr std::string_view numeric = "YymdHMSjeFT";
        for (std::size_t i = 0; i < format.size(); ++i)
        {
            if (format[i] != '%')
                continue;
            ++i;
            if (i == format.size() || numeric.find(format[i]) == std::string_view::npos)
                return false;
        }
        return true;
    }

    // strftime returns 0 (buffer contents unspecified) when the result does not fit
    std::string formatTm(const std::string_view format, const std::tm& tmVal)
    {
        std::array<char, 80> buffer{};
        const std::string fmtStr(format);
        const auto len = std::strftime(buffer.data(), buffer.size(), fmtStr.c_str(), &tmVal);
        return std::string(buffer.data(), len);
    }
}

void Clock::start()
{
    // Check and transition under one lock: two starters, or start vs stop, must not interleave
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_isRunning)
        return;
    m_startTime = std::chrono::steady_clock::now();
    m_threadId = std::this_thread::get_id();
    m_isRunning = true;   // publish last, after the thread id it guards
}

void Clock::stop()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_isRunning || (m_threadId != std::this_thread::get_id()))
        return;
    m_endTime = std::chrono::steady_clock::now();
    m_isRunning = false;
    m_condition.notify_one();
}

double Clock::getElapsedTime(const TimeUnits& units)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_isRunning || (m_threadId != std::this_thread::get_id()))
        return -1.0;

    // Fractional result: duration_cast truncated e.g. 0.999 s to 0
    switch (units)
    {
        case TimeUnits::SECONDS:
        return std::chrono::duration<double, std::ratio<1>>(m_endTime - m_startTime).count();
        case TimeUnits::MILLISECONDS:
            return std::chrono::duration<double, std::milli>(m_endTime - m_startTime).count();
        case TimeUnits::MICROSECONDS:
            return std::chrono::duration<double, std::micro>(m_endTime - m_startTime).count();
        case TimeUnits::NANOSECONDS:
            return std::chrono::duration<double, std::nano>(m_endTime - m_startTime).count();
        default:
            return -1.0;
    }
}

std::string Clock::getGmtTime() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto gmtTimeTm = toGmtTm(now);
    const auto* gmtTime = &gmtTimeTm;
    std::ostringstream oss;
    oss << std::put_time(gmtTime, "%c %Z");
    return oss.str();
}

std::string Clock::getLocalTime() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto localTimeTm = toLocalTm(now);
    const auto* localTime = &localTimeTm;
    std::ostringstream oss;
    oss << std::put_time(localTime, "%c %Z");
    return oss.str();
}

std::string Clock::getGmtTimeStr(const std::string_view format) const
{
    auto now = std::chrono::system_clock::now();
    auto nowTimeT = std::chrono::system_clock::to_time_t(now);
    return formatTm(format.empty() ? std::string_view(m_strFormat) : format, toGmtTm(nowTimeT));
}

std::string Clock::getLocalTimeStr(const std::string_view format) const
{
    auto nowTimeT = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto fmt = format.empty() ? std::string_view(m_strFormat) : format;
    // localtime_r runs on every call, so a time-zone change (tzset) is seen at once. The cache is keyed on the local
    // calendar fields, so it can only skip strftime (about half of a formatted record's time cost). Only formats made
    // of numeric conversions are kept: names (%B, %a, %Z ...) depend on the thread's locale, which can change inside
    // the same second. The storage is plain arrays, so it has no destructor and stays usable from static
    // destructors at exit.
    constexpr std::size_t maxFormat = 32;
    constexpr std::size_t maxText = 80;
    struct Cached
    {
        int year, mon, mday, hour, min, sec;   // every field a numeric conversion reads
        std::size_t formatLen;                 // 0 = empty
        std::size_t textLen;
        char format[maxFormat];
        char text[maxText];
    };
    thread_local Cached cached{};   // constant-initialized, trivially destructible
    const auto tmVal = toLocalTm(nowTimeT);
    const bool cacheable = fmt.size() < maxFormat && isNumericOnlyFormat(fmt);
    if (cacheable && cached.formatLen == fmt.size() && cached.year == tmVal.tm_year && cached.mon == tmVal.tm_mon
        && cached.mday == tmVal.tm_mday && cached.hour == tmVal.tm_hour && cached.min == tmVal.tm_min
        && cached.sec == tmVal.tm_sec && std::memcmp(cached.format, fmt.data(), fmt.size()) == 0)
        return std::string(cached.text, cached.textLen);
    auto text = formatTm(fmt, tmVal);
    if (cacheable && text.size() <= maxText)
    {
        cached.formatLen = 0;   // never matches while the entry is being rewritten
        std::memcpy(cached.format, fmt.data(), fmt.size());
        std::memcpy(cached.text, text.data(), text.size());
        cached.textLen = text.size();
        cached.year = tmVal.tm_year;
        cached.mon = tmVal.tm_mon;
        cached.mday = tmVal.tm_mday;
        cached.hour = tmVal.tm_hour;
        cached.min = tmVal.tm_min;
        cached.sec = tmVal.tm_sec;
        cached.formatLen = fmt.size();
    }
    return text;
}

std::string Clock::getDayOfWeek() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto localTimeTm = toLocalTm(now);
    const auto* localTime = &localTimeTm;
    std::ostringstream oss;
    oss << std::put_time(localTime, "%A");
    return oss.str();
}

std::string Clock::getMonth() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto localTimeTm = toLocalTm(now);
    const auto* localTime = &localTimeTm;
    std::ostringstream oss;
    oss << std::put_time(localTime, "%B");
    return oss.str();
}

std::string Clock::getYear() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto localTimeTm = toLocalTm(now);
    const auto* localTime = &localTimeTm;
    std::ostringstream oss;
    oss << std::put_time(localTime, "%Y");
    return oss.str();
}

std::tuple<int, int, int> Clock::getTimeOfTheDay() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto localTimeTm = toLocalTm(now);
    const auto* localTime = &localTimeTm;
    return std::make_tuple(localTime->tm_hour, localTime->tm_min, localTime->tm_sec);
}

std::tuple<int, int, int> Clock::getGmtTimeOfTheDay() const
{
    auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    const auto gmtTimeTm = toGmtTm(now);
    const auto* gmtTime = &gmtTimeTm;
    return std::make_tuple(gmtTime->tm_hour, gmtTime->tm_min, gmtTime->tm_sec);
}

