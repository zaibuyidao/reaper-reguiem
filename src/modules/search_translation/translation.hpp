#pragma once
#include <atomic>
#include <future>
#include <iterator>
#include <optional>
#include <string>

namespace translation {
enum class Provider { openai, google, deepseek, zhipu };
struct Service {
    const char *id, *name, *model, *environment, *url;
};
inline constexpr Service services[]={
    {"OpenAI", "OpenAI (GPT)", "gpt-4.1-mini", "OPENAI_API_KEY", "https://api.openai.com/v1/chat/completions"},
    {"Google", "Google (Gemini)", "gemini-4-hydrogen", "GEMINI_API_KEY", "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions"},
    {"DeepSeek", "DeepSeek", "deepseek-flash", "DEEPSEEK_API_KEY", "https://api.deepseek.com/chat/completions"},
    {"Zhipu", "Zhipu (GLM)", "glm-4-flash", "ZHIPU_API_KEY", "https://open.bigmodel.cn/api/paas/v4/chat/completions"}
};

enum class Style { keywords, description };
struct Context {
    std::string question,answer;
};
struct Request {
    Provider provider=Provider::zhipu;
    std::string key, model, target="English";
    std::string text;
    Style style=Style::keywords;
    bool append=false;
    std::optional<Context> previous;
};
struct Result {
    std::string text, error;
};
struct Response {
    int status{};
    std::string body;
};
using Transport=Response (*)(const char* url,const std::string& key,const std::string& json,
                             const std::atomic_bool& cancelled);
Response post(const char*,const std::string&,const std::string&,const std::atomic_bool&);
Response postLong(const char*,const std::string&,const std::string&,const std::atomic_bool&);
// Chat completions share provider selection, validation, HTTP and cancellation.
// Each operation owns its system prompt and output format.
Result complete(const Request&,const std::string& system,const std::atomic_bool&,Transport=post);
Result translate(const Request&,const std::atomic_bool& cancelled,Transport transport=post);

// Own one session per field. Only the worker touches the transport. All public
// methods run on the caller's thread, including shutdown before plugin unload.
class Session {
public:
    explicit Session(Transport transport=post):send(transport){}
    ~Session(){shutdown();}
    // A custom prompt uses the shared completion client without translation postprocessing.
    void start(Request request,std::string prompt={});
    void cancel();
    void shutdown();
    std::optional<Result> poll();
private:
    Transport send;
    struct Job { Request request; std::string prompt; };
    std::atomic_bool cancelled{false};
    std::future<Result> worker;
    std::optional<Job> queued;
};
}
