// Compiles the doctest framework implementation and provides main() exactly once.
// Every test executable links this via the shared aegis-test-main static library, so the
// framework impl is never recompiled per test binary. This TU contains no test cases.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <cstdio>

import std;

namespace
{
// Whether the run ended without a single case, which doctest itself calls a success
bool ranNoCase = false;

struct EmptyRunListener : doctest::IReporter
{
    explicit EmptyRunListener(const doctest::ContextOptions& /*options*/) {}

    void report_query(const doctest::QueryData& /*data*/) override {}
    void test_run_start() override {}
    void test_run_end(const doctest::TestRunStats& stats) override { ranNoCase = stats.numTestCasesPassingFilters == 0; }
    void test_case_start(const doctest::TestCaseData& /*data*/) override {}
    void test_case_reenter(const doctest::TestCaseData& /*data*/) override {}
    void test_case_end(const doctest::CurrentTestCaseStats& /*stats*/) override {}
    void test_case_exception(const doctest::TestCaseException& /*exception*/) override {}
    void subcase_start(const doctest::SubcaseSignature& /*subcase*/) override {}
    void subcase_end() override {}
    void log_assert(const doctest::AssertData& /*data*/) override {}
    void log_message(const doctest::MessageData& /*data*/) override {}
    void test_case_skipped(const doctest::TestCaseData& /*data*/) override {}
};
}

REGISTER_LISTENER("empty-run", 1, EmptyRunListener);

int main(int argc, char** argv)
{
    doctest::Context context{ argc, argv };
    const int result = context.run();
    if (ranNoCase)
    {
        std::fputs("error: no test case matches the filter\n", stderr);
        return 1;
    }
    return result;
}
