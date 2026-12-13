/*
 * Compile-and-run checks that the logging macros do not depend on how the caller imported the library:
 * only the helper functions are imported, never the whole namespace, and a caller's own names that look
 * like library internals must not change what the macros mean.
 */
#include "LOGGER_MACROS.hpp"

#include <gtest/gtest.h>

namespace
{
    // Caller-owned names that must not hijack the macros' level test
    enum class LOG_TYPE { Mine };
    [[maybe_unused]] bool isLogEnabled(LOG_TYPE) { return false; }

    void selectiveImport()
    {
        using logger::log_info;
        using logger::log_warn;
        using logger::log_err;
        using logger::log_imp;
        using logger::log_list;
        using logger::log_entry;
        using logger::log_exit;
        using logger::log_dbg;
        LOG_INFO("selective import");
        LOG_IMP("selective import");
        LOG_WARN("selective import");
        LOG_ERR("selective import");
        LOG_DBG("selective import");
        LOG_ENTRY("selective import");
        LOG_EXIT("selective import");
        LOG_ENTRY_DBG("selective import");
        LOG_EXIT_DBG("selective import");
        LOG_LIST(std::vector<std::string>{"item"}, "selective import");
    }
}

TEST(MacroHygieneTest, macrosCompileWithSelectiveImportsAndCallerNamesThatClash)
{
    EXPECT_NO_THROW(selectiveImport());
}
