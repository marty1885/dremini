#pragma once

#include <drogon/HttpTypes.h>
#include <drogon/HttpResponse.h>
#include <drogon/drogon.h>
#include <trantor/net/EventLoop.h>
#include <trantor/net/InetAddress.h>
#include <trantor/net/Certificate.h>
#include <trantor/net/TLSPolicy.h>
#include <trantor/net/callbacks.h>

#include <functional>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <stdexcept>
#include <vector>

#ifdef __cpp_impl_coroutine
#include <drogon/utils/coroutine.h>
#endif

// Forward declaration of heavy trantor classes
namespace trantor
{
class TcpClient;
class Resolver;
}

namespace dremini
{

using ServerTrustDecision = std::function<void(bool accept)>;
using ServerTrust = std::function<void(std::string endpoint,
                                       trantor::CertificatePtr certificate,
                                       ServerTrustDecision decide)>;
using PeerAddressPolicy = std::function<bool(const trantor::InetAddress&)>;
inline const ServerTrust kNoVerification =
    [](std::string, trantor::CertificatePtr, ServerTrustDecision decide) { decide(true); };
inline const PeerAddressPolicy kAllowAnyPeerAddress =
    [](const trantor::InetAddress&) { return true; };

/// Builds a Gemini TLS policy. Certificate validation is an explicit property
/// of the returned policy; callers may further customize it before use.
inline trantor::TLSPolicyPtr geminiTlsPolicy(bool requirePkix = false)
{
    auto policy = trantor::TLSPolicy::defaultClientPolicy();
    policy->setValidate(requirePkix).setUseSystemCertStore(requirePkix);
    return policy;
}

/// Builds a Gemini TLS policy with a client certificate. The certificate file
/// may contain the leaf certificate followed by its chain.
inline trantor::TLSPolicyPtr withClientCert(const std::string& certificatePath,
                                            const std::string& privateKeyPath,
                                            bool requirePkix = false)
{
    auto policy = geminiTlsPolicy(requirePkix);
    policy->setCertPath(certificatePath).setKeyPath(privateKeyPath);
    return policy;
}

namespace internal
{

std::optional<int> parseGeminiStatus(std::string_view status);

class GeminiClient : public std::enable_shared_from_this<GeminiClient>
{
public:
    GeminiClient(std::string url, trantor::EventLoop* loop, double timeout = 0,
                 intmax_t maxBodySize = 0x2000000, double maxTransferDuration = 900,
                 ServerTrust trust = kNoVerification,
                 PeerAddressPolicy peerAddressPolicy = kAllowAnyPeerAddress,
                 bool requirePkix = false);
    GeminiClient(std::string url, trantor::EventLoop* loop, double timeout,
                 intmax_t maxBodySize, double maxTransferDuration, ServerTrust trust,
                 PeerAddressPolicy peerAddressPolicy, trantor::TLSPolicyPtr tlsPolicy);
    GeminiClient(std::string url, trantor::EventLoop* loop, double timeout,
                 intmax_t maxBodySize, double maxTransferDuration,
                 trantor::TLSPolicyPtr tlsPolicy);
    GeminiClient(std::string url, trantor::EventLoop* loop, double timeout,
                 intmax_t maxBodySize, double maxTransferDuration, std::nullptr_t)
        : GeminiClient(std::move(url), loop, timeout, maxBodySize, maxTransferDuration,
                       trantor::TLSPolicyPtr{})
    {
    }
    void fire();
    void setCallback(const drogon::HttpReqCallback& callback)
    {
        callback_ = callback;
    }
    void setCallback(drogon::HttpReqCallback&& callback)
    {
        callback_ = std::move(callback);
    }

    /**
     * @brief Set a set of allowed MIMEs for the response. If the response is 20 OK but the returned MIME is not in the set,
     *       the client immediately closes the connection and uses the header as is with empty body. Akin to the HEAD method
     *       when MIME is not in the set
     * 
     * @param mimes the set of allowed MIMEs.
     */
    void setMimes(const std::vector<std::string>& mimes)
    {
        downloadMimes_ = mimes;
    }

protected:
    void fireInLoop();
    void startRequestTimerInLoop();
    void connectNextAddressInLoop();
    void sendRequestInLoop();
    void onRecvMessage(const trantor::TcpConnectionPtr &connPtr,
                    trantor::MsgBuffer *msg);
    void haveResult(drogon::ReqResult result, const trantor::MsgBuffer* msg);
    const char *phaseName() const;

    // User specifable values
    trantor::EventLoop* loop_;
    double timeout_;
    drogon::HttpReqCallback callback_;
    std::string url_;
    intmax_t maxBodySize_;
    double maxTransferDuration_;
    trantor::TLSPolicyPtr tlsPolicy_;

    // Internal state
    std::shared_ptr<trantor::TcpClient> client_;
    std::string host_;
    uint16_t port_;
    trantor::InetAddress peerAddress_;
    std::vector<trantor::InetAddress> peerAddresses_;
    size_t nextPeerAddress_{0};
    int responseStatus_ = 0;
    std::string resoneseMeta_;
    trantor::TimerId timeoutTimerId_;
    std::vector<std::string> downloadMimes_;
    trantor::TimerId transferTimerId_;
    bool requestTimerActive_ = false;
    bool transferTimerActive_ = false;
    enum class Phase
    {
        Resolving,
        ConnectingOrTls,
        VerifyingPeer,
        AwaitingHeader,
        ReceivingBody,
        Complete
    };
    Phase phase_{Phase::Resolving};
    bool callbackCalled_ = false;
    ServerTrust trust_;
    PeerAddressPolicy peerAddressPolicy_;
};

}

void sendRequest(const std::string& url, const drogon::HttpReqCallback& callback, double timeout = 0
    , trantor::EventLoop* loop=drogon::app().getLoop(), intmax_t maxBodySize = -1, const std::vector<std::string>& mimes = {}
    , double maxTransferDuration=0, ServerTrust trust = kNoVerification
    , PeerAddressPolicy peerAddressPolicy = kAllowAnyPeerAddress, bool requirePkix = false);
void sendRequest(const std::string& url, const drogon::HttpReqCallback& callback, double timeout,
    trantor::EventLoop* loop, intmax_t maxBodySize, const std::vector<std::string>& mimes,
    double maxTransferDuration, ServerTrust trust, PeerAddressPolicy peerAddressPolicy,
    trantor::TLSPolicyPtr tlsPolicy);
void sendRequest(const std::string& url, const drogon::HttpReqCallback& callback, double timeout,
    trantor::EventLoop* loop, intmax_t maxBodySize, const std::vector<std::string>& mimes,
    double maxTransferDuration, trantor::TLSPolicyPtr tlsPolicy);
inline void sendRequest(const std::string& url, const drogon::HttpReqCallback& callback,
    double timeout, trantor::EventLoop* loop, intmax_t maxBodySize,
    const std::vector<std::string>& mimes, double maxTransferDuration, std::nullptr_t)
{
    sendRequest(url, callback, timeout, loop, maxBodySize, mimes, maxTransferDuration,
                trantor::TLSPolicyPtr{});
}

#ifdef __cpp_impl_coroutine
namespace internal
{

struct [[nodiscard]] GeminiRespAwaiter
{
    GeminiRespAwaiter(std::string url, trantor::EventLoop* loop, double timeout = 10, intmax_t maxBodySize = -1, const std::vector<std::string>& mimes = {}
        , double maxTransferDuration=0, ServerTrust trust = kNoVerification
        , PeerAddressPolicy peerAddressPolicy = kAllowAnyPeerAddress, bool requirePkix = false)
        : url_(url), loop_(loop), timeout_(timeout), maxBodySize_(maxBodySize), mimes_(mimes), maxTransferDuration_(maxTransferDuration),
          trust_(std::move(trust)), peerAddressPolicy_(std::move(peerAddressPolicy)),
          tlsPolicy_(geminiTlsPolicy(requirePkix))
    {
    }

    GeminiRespAwaiter(std::string url, trantor::EventLoop* loop, double timeout,
        intmax_t maxBodySize, const std::vector<std::string>& mimes,
        double maxTransferDuration, trantor::TLSPolicyPtr tlsPolicy)
        : GeminiRespAwaiter(std::move(url), loop, timeout, maxBodySize, mimes,
                            maxTransferDuration, kNoVerification, kAllowAnyPeerAddress,
                            false)
    {
        tlsPolicy_ = tlsPolicy ? std::make_shared<trantor::TLSPolicy>(*tlsPolicy)
                               : geminiTlsPolicy();
    }

    GeminiRespAwaiter(std::string url, trantor::EventLoop* loop, double timeout,
        intmax_t maxBodySize, const std::vector<std::string>& mimes,
        double maxTransferDuration, std::nullptr_t)
        : GeminiRespAwaiter(std::move(url), loop, timeout, maxBodySize, mimes,
                            maxTransferDuration, trantor::TLSPolicyPtr{})
    {
    }

    GeminiRespAwaiter(const GeminiRespAwaiter&) = delete;
    GeminiRespAwaiter& operator=(const GeminiRespAwaiter&) = delete;
    GeminiRespAwaiter(GeminiRespAwaiter&&) = default;
    GeminiRespAwaiter& operator=(GeminiRespAwaiter&&) = default;

    bool await_ready() noexcept
    {
        return false;
    }

    void await_suspend(std::coroutine_handle<> handle)
    {
        using namespace drogon;
        state_->handle = handle;
        std::weak_ptr<State> weakState = state_;
        sendRequest(url_, [weakState](ReqResult res, HttpResponsePtr resp){
            auto state = weakState.lock();
            if(!state)
                return;
            if (res == ReqResult::Ok)
                state->response = std::move(resp);
            else
            {
                std::string reason;
                if (res == ReqResult::BadResponse)
                    reason = "BadResponse";
                else if (res == ReqResult::NetworkFailure)
                    reason = "NetworkFailure";
                else if (res == ReqResult::BadServerAddress)
                    reason = "BadServerAddress";
                else if (res == ReqResult::Timeout)
                    reason = "Timeout";
                else if(res == ReqResult::HandshakeError)
                    reason = "HandshakeError";
                else if(res == ReqResult::InvalidCertificate)
                    reason = "InvalidCertificate";
                state->exception = std::make_exception_ptr(std::runtime_error(reason));
            }
            state->handle.resume();
        }, timeout_, loop_, maxBodySize_, mimes_, maxTransferDuration_, std::move(trust_),
           std::move(peerAddressPolicy_), std::move(tlsPolicy_));
    }

    drogon::HttpResponsePtr await_resume()
    {
        if(state_->exception)
            std::rethrow_exception(state_->exception);
        return std::move(*state_->response);
    }

private:
    struct State
    {
        std::optional<drogon::HttpResponsePtr> response;
        std::exception_ptr exception;
        std::coroutine_handle<> handle;
    };

    std::string url_;
    trantor::EventLoop* loop_;
    double timeout_;
    intmax_t maxBodySize_;
    std::vector<std::string> mimes_;
    double maxTransferDuration_;
    ServerTrust trust_;
    PeerAddressPolicy peerAddressPolicy_;
    trantor::TLSPolicyPtr tlsPolicy_;
    std::shared_ptr<State> state_ = std::make_shared<State>();
};
}

inline internal::GeminiRespAwaiter sendRequestCoro(const std::string& url, double timeout = 10
    , trantor::EventLoop* loop=drogon::app().getLoop(), intmax_t maxBodySize = -1, const std::vector<std::string>& mimes = {}
    , double maxTransferDuration = 0, ServerTrust trust = kNoVerification
    , PeerAddressPolicy peerAddressPolicy = kAllowAnyPeerAddress, bool requirePkix = false)
{
    return internal::GeminiRespAwaiter(url, loop, timeout, maxBodySize, mimes, maxTransferDuration,
                                      std::move(trust), std::move(peerAddressPolicy), requirePkix);
}

inline internal::GeminiRespAwaiter sendRequestCoro(const std::string& url, double timeout,
    trantor::EventLoop* loop, intmax_t maxBodySize, const std::vector<std::string>& mimes,
    double maxTransferDuration, trantor::TLSPolicyPtr tlsPolicy)
{
    return internal::GeminiRespAwaiter(url, loop, timeout, maxBodySize, mimes,
                                      maxTransferDuration, std::move(tlsPolicy));
}

inline internal::GeminiRespAwaiter sendRequestCoro(const std::string& url, double timeout,
    trantor::EventLoop* loop, intmax_t maxBodySize, const std::vector<std::string>& mimes,
    double maxTransferDuration, std::nullptr_t)
{
    return sendRequestCoro(url, timeout, loop, maxBodySize, mimes, maxTransferDuration,
                           trantor::TLSPolicyPtr{});
}

#endif


}
