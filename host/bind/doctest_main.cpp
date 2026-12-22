// The doctest binary's main: tests/test_doctest.py runs it, every case in one run. A case that computes past CASE_S of
// its own CPU time (a loop that never ends) stops the run, named, by itself: whoever started it may be gone.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <signal.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

namespace {
const int CASE_S = 20; // the longest takes 0.3 s
const char *running = "", *running_file = "";

void hung(int) {
    for (const char* part : {"\nHUNG: ", running, " (", running_file, ") ran past its CPU time\n"})
        if (write(2, part, strlen(part)) < 0) break;
    _exit(124);
}

struct CaseLimit : doctest::IReporter {
    explicit CaseLimit(const doctest::ContextOptions&) { signal(SIGPROF, hung); }
    void limit(int seconds) {
        const itimerval time = {{0, 0}, {seconds, 0}};
        setitimer(ITIMER_PROF, &time, 0);
    }
    void test_case_start(const doctest::TestCaseData& data) override {
        running = data.m_name;
        running_file = data.m_file.c_str();
        limit(CASE_S);
    }
    void test_case_end(const doctest::CurrentTestCaseStats&) override { limit(0); }
    void report_query(const doctest::QueryData&) override {}
    void test_run_start() override {}
    void test_run_end(const doctest::TestRunStats&) override {}
    void test_case_reenter(const doctest::TestCaseData&) override {}
    void test_case_exception(const doctest::TestCaseException&) override {}
    void subcase_start(const doctest::SubcaseSignature&) override {}
    void subcase_end() override {}
    void log_assert(const doctest::AssertData&) override {}
    void log_message(const doctest::MessageData&) override {}
    void test_case_skipped(const doctest::TestCaseData&) override {}
};
REGISTER_LISTENER("case-limit", 1, CaseLimit);
}
