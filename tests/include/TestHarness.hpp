#pragma once

#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <chrono>
#include <cmath>
#include <sstream>
#include <iomanip>
#include <exception>

namespace tapedb::test {

struct TestFailure {
    std::string file;
    int line{0};
    std::string expression;
    std::string message;
};

struct TestResult {
    std::string suiteName;
    std::string testName;
    bool passed{true};
    double elapsedMs{0.0};
    int assertionsTotal{0};
    int assertionsPassed{0};
    std::vector<TestFailure> failures;
};

class TestContext {
public:
    TestContext(const std::string& suite, const std::string& test)
        : suiteName_(suite), testName_(test) {}

    void recordPass() {
        ++assertionsTotal_;
        ++assertionsPassed_;
    }

    void recordFail(const std::string& file, int line, const std::string& expr, const std::string& msg = "") {
        ++assertionsTotal_;
        failures_.push_back({file, line, expr, msg});
    }

    TestResult getResult(double elapsedMs) const {
        TestResult res;
        res.suiteName = suiteName_;
        res.testName = testName_;
        res.passed = failures_.empty();
        res.elapsedMs = elapsedMs;
        res.assertionsTotal = assertionsTotal_;
        res.assertionsPassed = assertionsPassed_;
        res.failures = failures_;
        return res;
    }

private:
    std::string suiteName_;
    std::string testName_;
    int assertionsTotal_{0};
    int assertionsPassed_{0};
    std::vector<TestFailure> failures_;
};

class TestCase {
public:
    virtual ~TestCase() = default;
    virtual void run(TestContext& ctx) = 0;
    virtual std::string getSuiteName() const = 0;
    virtual std::string getTestName() const = 0;
};

class TestRegistry {
public:
    static TestRegistry& instance() {
        static TestRegistry reg;
        return reg;
    }

    void registerTest(std::unique_ptr<TestCase> test) {
        tests_.push_back(std::move(test));
    }

    const std::vector<std::unique_ptr<TestCase>>& getTests() const {
        return tests_;
    }

private:
    std::vector<std::unique_ptr<TestCase>> tests_;
};

struct TestRegistrar {
    explicit TestRegistrar(std::unique_ptr<TestCase> test) {
        TestRegistry::instance().registerTest(std::move(test));
    }
};

inline int runAllTests(int argc, char* argv[]) {
    std::string filter;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("--filter=", 0) == 0) {
            filter = arg.substr(9);
        }
    }

    const auto& tests = TestRegistry::instance().getTests();
    std::cout << "\n=================================================================\n";
    std::cout << " TapeDB Headless Test Runner (C++20)\n";
    std::cout << " Found " << tests.size() << " registered test cases.\n";
    if (!filter.empty()) {
        std::cout << " Active filter: \"" << filter << "\"\n";
    }
    std::cout << "=================================================================\n\n";

    int totalRun = 0;
    int totalPassed = 0;
    int totalFailed = 0;
    double totalTimeMs = 0.0;

    for (const auto& test : tests) {
        std::string fullName = test->getSuiteName() + "." + test->getTestName();
        if (!filter.empty() && fullName.find(filter) == std::string::npos) {
            continue;
        }

        std::cout << "[ RUN      ] " << fullName << "\n";
        TestContext ctx(test->getSuiteName(), test->getTestName());

        auto start = std::chrono::high_resolution_clock::now();
        try {
            test->run(ctx);
        } catch (const std::exception& e) {
            ctx.recordFail(__FILE__, __LINE__, "test->run(ctx)", std::string("Unhandled std::exception: ") + e.what());
        } catch (...) {
            ctx.recordFail(__FILE__, __LINE__, "test->run(ctx)", "Unhandled non-std exception");
        }
        auto end = std::chrono::high_resolution_clock::now();
        double elapsedMs = std::chrono::duration<double, std::milli>(end - start).count();
        totalTimeMs += elapsedMs;

        TestResult res = ctx.getResult(elapsedMs);
        ++totalRun;

        if (res.passed) {
            ++totalPassed;
            std::cout << "[       OK ] " << fullName << " (" << std::fixed << std::setprecision(2) << elapsedMs << " ms, "
                      << res.assertionsPassed << " assertions)\n";
        } else {
            ++totalFailed;
            std::cout << "[  FAILED  ] " << fullName << " (" << std::fixed << std::setprecision(2) << elapsedMs << " ms)\n";
            for (const auto& f : res.failures) {
                std::cout << "             " << f.file << ":" << f.line << ": Failure in assertion: " << f.expression << "\n";
                if (!f.message.empty()) {
                    std::cout << "             " << f.message << "\n";
                }
            }
        }
    }

    std::cout << "\n-----------------------------------------------------------------\n";
    std::cout << " Total tests run: " << totalRun << "\n";
    std::cout << " Passed:          " << totalPassed << "\n";
    std::cout << " Failed:          " << totalFailed << "\n";
    std::cout << " Total duration:  " << std::fixed << std::setprecision(2) << totalTimeMs << " ms\n";
    std::cout << "-----------------------------------------------------------------\n";

    if (totalFailed == 0 && totalRun > 0) {
        std::cout << " >>> ALL TESTS PASSED <<<\n\n";
        return 0;
    } else {
        std::cout << " >>> SOME TESTS FAILED <<<\n\n";
        return 1;
    }
}

} // namespace tapedb::test

#define TEST_CASE(Suite, Name) \
    class Suite##_##Name##_Test : public ::tapedb::test::TestCase { \
    public: \
        void run(::tapedb::test::TestContext& _ctx) override; \
        std::string getSuiteName() const override { return #Suite; } \
        std::string getTestName() const override { return #Name; } \
    }; \
    static ::tapedb::test::TestRegistrar _reg_##Suite##_##Name(std::make_unique<Suite##_##Name##_Test>()); \
    void Suite##_##Name##_Test::run(::tapedb::test::TestContext& _ctx)

#define EXPECT_TRUE(cond) \
    do { \
        if (cond) { \
            _ctx.recordPass(); \
        } else { \
            _ctx.recordFail(__FILE__, __LINE__, #cond, "Expected: true, Got: false"); \
        } \
    } while (false)

#define EXPECT_FALSE(cond) \
    do { \
        if (!(cond)) { \
            _ctx.recordPass(); \
        } else { \
            _ctx.recordFail(__FILE__, __LINE__, #cond, "Expected: false, Got: true"); \
        } \
    } while (false)

#define EXPECT_EQ(a, b) \
    do { \
        if ((a) == (b)) { \
            _ctx.recordPass(); \
        } else { \
            std::ostringstream _oss; \
            _oss << "Expected (" << #a << " == " << #b << ") | Actual: [" << (a) << "] vs [" << (b) << "]"; \
            _ctx.recordFail(__FILE__, __LINE__, #a " == " #b, _oss.str()); \
        } \
    } while (false)

#define EXPECT_NEAR(a, b, tol) \
    do { \
        auto _diff = std::abs((a) - (b)); \
        if (_diff <= (tol)) { \
            _ctx.recordPass(); \
        } else { \
            std::ostringstream _oss; \
            _oss << "Expected (" << #a << " ≈ " << #b << " within " << (tol) << ") | Difference: " << _diff \
                 << " (actual: " << (a) << ", expected: " << (b) << ")"; \
            _ctx.recordFail(__FILE__, __LINE__, #a " ≈ " #b, _oss.str()); \
        } \
    } while (false)

#define EXPECT_THROW(expr, exc_type) \
    do { \
        bool _threwExpected = false; \
        try { \
            expr; \
        } catch (const exc_type&) { \
            _threwExpected = true; \
        } catch (const std::exception& _e) { \
            _ctx.recordFail(__FILE__, __LINE__, #expr, std::string("Caught unexpected std::exception: ") + _e.what()); \
            break; \
        } catch (...) { \
            _ctx.recordFail(__FILE__, __LINE__, #expr, "Caught unexpected non-std exception"); \
            break; \
        } \
        if (_threwExpected) { \
            _ctx.recordPass(); \
        } else { \
            _ctx.recordFail(__FILE__, __LINE__, #expr, "Expected exception " #exc_type " was NOT thrown"); \
        } \
    } while (false)

#define EXPECT_NO_THROW(expr) \
    do { \
        try { \
            expr; \
            _ctx.recordPass(); \
        } catch (const std::exception& _e) { \
            _ctx.recordFail(__FILE__, __LINE__, #expr, std::string("Unexpected exception: ") + _e.what()); \
        } catch (...) { \
            _ctx.recordFail(__FILE__, __LINE__, #expr, "Unexpected non-std exception thrown"); \
        } \
    } while (false)
