#include "Platform/LoopbackRedirectListener.h"
#include "Platform/HttpClient.h"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>

namespace GameEngine::Platform
{
namespace
{

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr std::string_view kPage = "<p>Signed in. You can close this tab.</p>";

class LoopbackRedirectListenerTests : public ::testing::Test
{
protected:
    void SetUp() override
    {
        std::string error;
        ASSERT_TRUE(m_Listener.Open(error)) << error;
        ASSERT_NE(m_Listener.Port(), 0);
    }

    // Starts the wait on a worker thread, as the caller of the listener does.
    std::future<LoopbackRedirectResult> WaitAsync(Clock::duration limit)
    {
        return std::async(std::launch::async, [this, deadline = Clock::now() + limit] {
            return m_Listener.WaitForRedirect("/callback", kPage, deadline, m_Cancellation);
        });
    }

    HttpClient::HttpResponse Get(const std::string& target,
                                 const std::unordered_map<std::string, std::string>& headers = {}) const
    {
        HttpClient::GetOptions options;
        options.Timeout = 10s;
        return HttpClient::Get("http://127.0.0.1:" + std::to_string(m_Listener.Port()) + target, headers, options);
    }

    LoopbackRedirectListener m_Listener;
    std::atomic<bool> m_Cancellation{false};
};

TEST_F(LoopbackRedirectListenerTests, ReturnsTheDecodedCodeAndStateAndServesThePage)
{
    std::future<LoopbackRedirectResult> wait = WaitAsync(10s);

    const HttpClient::HttpResponse response = Get("/callback?code=a%2Fb+c&state=x%20y%3D");
    EXPECT_EQ(response.statusCode, 200) << response.error;
    EXPECT_EQ(response.body, kPage);

    const LoopbackRedirectResult result = wait.get();
    ASSERT_EQ(result.Status, LoopbackRedirectStatus::Received) << result.Error;
    ASSERT_NE(result.Query.Find("code"), nullptr);
    ASSERT_NE(result.Query.Find("state"), nullptr);
    EXPECT_EQ(*result.Query.Find("code"), "a/b c");
    EXPECT_EQ(*result.Query.Find("state"), "x y=");
    EXPECT_EQ(m_Listener.Port(), 0) << "the listener closes when the wait ends";
}

TEST_F(LoopbackRedirectListenerTests, AnswersAnotherPathWith404AndKeepsWaiting)
{
    std::future<LoopbackRedirectResult> wait = WaitAsync(10s);

    EXPECT_EQ(Get("/favicon.ico").statusCode, 404);
    EXPECT_EQ(wait.wait_for(0s), std::future_status::timeout);

    EXPECT_EQ(Get("/callback?code=after").statusCode, 200);
    const LoopbackRedirectResult result = wait.get();
    ASSERT_EQ(result.Status, LoopbackRedirectStatus::Received) << result.Error;
    ASSERT_NE(result.Query.Find("code"), nullptr);
    EXPECT_EQ(*result.Query.Find("code"), "after");
}

TEST_F(LoopbackRedirectListenerTests, EndsAtTheDeadline)
{
    const Clock::time_point start = Clock::now();
    const LoopbackRedirectResult result =
        m_Listener.WaitForRedirect("/callback", kPage, start + 300ms, m_Cancellation);
    const Clock::duration elapsed = Clock::now() - start;

    EXPECT_EQ(result.Status, LoopbackRedirectStatus::TimedOut);
    EXPECT_TRUE(result.Query.Empty());
    EXPECT_GE(elapsed, 300ms);
    EXPECT_LT(elapsed, 2s);
}

TEST_F(LoopbackRedirectListenerTests, EndsSoonAfterCancellation)
{
    std::future<LoopbackRedirectResult> wait = WaitAsync(30s);
    std::this_thread::sleep_for(100ms);
    const Clock::time_point cancelled = Clock::now();
    m_Cancellation = true;

    ASSERT_EQ(wait.wait_for(2s), std::future_status::ready);
    EXPECT_LT(Clock::now() - cancelled, 1s);
    EXPECT_EQ(wait.get().Status, LoopbackRedirectStatus::Cancelled);
}

TEST_F(LoopbackRedirectListenerTests, RefusesAHeadOver8KiBAndKeepsWaiting)
{
    std::future<LoopbackRedirectResult> wait = WaitAsync(10s);

    const HttpClient::HttpResponse oversize = Get("/callback?code=oversize", {{"X-Padding", std::string(9000, 'a')}});
    EXPECT_NE(oversize.statusCode, 200);
    EXPECT_EQ(wait.wait_for(0s), std::future_status::timeout);

    EXPECT_EQ(Get("/callback?code=small").statusCode, 200);
    const LoopbackRedirectResult result = wait.get();
    ASSERT_EQ(result.Status, LoopbackRedirectStatus::Received) << result.Error;
    ASSERT_NE(result.Query.Find("code"), nullptr);
    EXPECT_EQ(*result.Query.Find("code"), "small");
}

} // namespace
} // namespace GameEngine::Platform
