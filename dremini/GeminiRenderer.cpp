#include "GeminiRenderer.hpp"
#include "GeminiParser.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <drogon/utils/Utilities.h>
#include <drogon/HttpViewData.h>

#include <map>
#include <numeric>
#include <optional>
#include <stack>
#include <string_view>

using namespace drogon;
using namespace dremini;

struct ParserState
{
    std::string result;
    size_t pos = 0;
    bool in_code = false;
    bool in_italic = false;
    bool in_strong = false;
    bool in_strike = false;
    std::stack<std::string> styles;
    std::stack<char> style_symbols;
};

static std::string renderPlainText(const std::string_view input)
{
    // Each speculative state duplicates the accumulated output. Limit the
    // alternatives so deliberately unbalanced marker sequences remain linear
    // in input size rather than growing exponentially.
    constexpr size_t max_backtrack_states = 8;
    // No special character -> No need to parse
    if(input.find_first_of("*_`~") == std::string_view::npos)
        return std::string(input);

    std::vector<ParserState> state_stack;
    state_stack.reserve(5);
    state_stack.push_back({});
    state_stack.back().result.reserve(input.size() / 2);

    while(!state_stack.empty()) {
        auto& state = state_stack.front();
        // Finish parsing. Return if we are in an accept state.
        if(state.pos >= input.size()) {
            if(state.styles.empty())
                return state.result;
            else {
                if(state_stack.size() != 1) {
                    std::swap(*state_stack.begin(), *state_stack.rbegin());
                }
                state_stack.pop_back();
                continue;
            }
        }

        // Process all normal text in a single go. Faster then character by character
        auto remain = input.substr(state.pos);
        auto n = remain.find_first_of("`*_~");
        if(n == std::string_view::npos) {
            state.result += remain;
            state.pos = input.size();
            continue;
        }
        state.result += remain.substr(0, n);
        state.pos += n;
        const char ch = input[state.pos++];
        if(ch == '`') {
            if(state.in_code && !state.styles.empty() && state.styles.top() == "code") {
                state.in_code = false;
                state.result += "</code>";
                state.styles.pop();
            } else if(state.in_code == false) {
                auto backtrack_state = state;
                backtrack_state.result += ch;

                state.in_code = true;
                state.result += "<code>";
                state.styles.push("code");

                // NOTE: Always push at the end to avoid invalidating iterators
                if(state_stack.size() < max_backtrack_states)
                    state_stack.emplace_back(std::move(backtrack_state));
            }
        }
        else if((ch == '*' || ch == '_') && !state.in_code) {
            bool could_be_strong = state.pos < input.size() && input[state.pos] == ch;

            if(could_be_strong) {
                bool prev_is_allowed = false;
                // * is allowed anywhere in the text. But _ must proceed with a space, * or line start
                if(ch == '*') {
                    prev_is_allowed = true;
                } else {
                    // _ must be preceded by a space, * or line start
                    if(state.pos > 2 && (input[state.pos - 2] == ' ' || input[state.pos - 2] == '*'))
                        prev_is_allowed = true;
                    else if(state.pos-1 == 0)
                        prev_is_allowed = true;
                }
                bool prev_is_space = state.pos > 2 && input[state.pos - 2] == ' ';
                state.pos += 1;
                bool next_is_space = state.pos < input.size() && input[state.pos] == ' ';

                if(state.in_strong && !state.styles.empty() && state.styles.top() == "strong" && !prev_is_space
                    && state.style_symbols.top() == ch) {
                    state.in_strong = false;
                    state.result += "</strong>";
                    state.styles.pop();
                    state.style_symbols.pop();
                } else if(state.in_strong == false && !next_is_space && prev_is_allowed) {
                    auto backtrack_state = state;
                    backtrack_state.result += std::string(2, ch);

                    state.in_strong = true;
                    state.result += "<strong>";
                    state.styles.push("strong");
                    state.style_symbols.push(ch);

                    if(state_stack.size() < max_backtrack_states)
                        state_stack.emplace_back(std::move(backtrack_state));
                } else {
                    state.result += std::string(2, ch);
                }
            }
            else {
                bool next_is_space = state.pos < input.size() && input[state.pos] == ' ';
                bool prev_is_space = state.pos > 2 && input[state.pos - 2] == ' ';
                bool prev_is_allowed = false;
                // * is allowed anywhere in the text. But _ must proceed with a space, * or line start
                if(ch == '*') {
                    prev_is_allowed = true;
                } else {
                    // _ must be preceded by a space, * or line start
                    if(state.pos > 2 && (input[state.pos - 2] == ' ' || input[state.pos - 2] == '*'))
                        prev_is_allowed = true;
                    else if(state.pos-1 == 0)
                        prev_is_allowed = true;
                }
                if(state.in_italic && !state.styles.empty() && state.styles.top() == "italic" && !prev_is_space
                    && state.style_symbols.top() == ch) {
                    state.in_italic = false;
                    state.result += "</i>";
                    state.styles.pop();
                    state.style_symbols.pop();
                } else if(state.in_italic == false && !next_is_space && prev_is_allowed) {
                    auto backtrack_state = state;
                    backtrack_state.result += ch;

                    state.in_italic = true;
                    state.result += "<i>";
                    state.styles.push("italic");
                    state.style_symbols.push(ch);

                    if(state_stack.size() < max_backtrack_states)
                        state_stack.emplace_back(std::move(backtrack_state));
                } else {
                    state.result += ch;
                }
            }
        }
        else if(ch == '~' && !state.in_code) {
            bool could_be_strike = state.pos < input.size() && input[state.pos] == ch;
            if(could_be_strike) {
                state.pos += 1;
                bool prev_is_space = state.pos > 2 && input[state.pos - 2] == ' ';
                bool next_is_space = state.pos < input.size() && input[state.pos] == ' ';

                if(state.in_strike && !state.styles.empty() && state.styles.top() == "strike" && !prev_is_space
                    && state.style_symbols.top() == ch) {
                    state.in_strike = false;
                    state.result += "</strike>";
                    state.styles.pop();
                    state.style_symbols.pop();
                } else if(state.in_strike == false && !next_is_space) {
                    auto backtrack_state = state;
                    backtrack_state.result += std::string(2, ch);

                    state.in_strike = true;
                    state.result += "<strike>";
                    state.styles.push("strike");
                    state.style_symbols.push(ch);

                    if(state_stack.size() < max_backtrack_states)
                        state_stack.emplace_back(std::move(backtrack_state));
                } else {
                    state.result += std::string(2, ch);
                }
            }
            else {
                state.result += ch;
            }
        }
        else {
            state.result += ch;
        }
    }

    // Formatting is optional. If every speculative parse is invalid, retain
    // the already escaped source as plain text rather than throwing from a
    // request callback.
    return std::string(input);
}

static std::string htmlEscape(const std::string_view input)
{
    return HttpViewData::htmlTranslate(std::string{input});
}

static bool hasForbiddenUrlCharacter(const std::string_view value)
{
    return std::any_of(value.begin(), value.end(), [](const unsigned char character) {
        return character < 0x20 || character == 0x7f;
    });
}

static bool isAllowedUrlScheme(const std::string_view scheme)
{
    constexpr std::array<std::string_view, 8> allowed_schemes{
        "gemini", "titan", "http", "https", "mailto", "misfin", "spartan", "gopher"};
    return std::any_of(allowed_schemes.begin(), allowed_schemes.end(), [scheme](const auto allowed) {
        return scheme == allowed;
    });
}

// Gemtext link targets are data, not HTML. Do not turn active browser URL
// schemes such as javascript: or data: into attributes in the HTTP renderer.
static std::optional<std::string> htmlLinkTarget(std::string_view value)
{
    if (value.empty() || value.substr(0, 2) == "//" || hasForbiddenUrlCharacter(value)) return std::nullopt;
    const auto colon = value.find(':');
    if (colon != std::string_view::npos)
    {
        if (colon == 0) return std::nullopt;
        for (std::size_t index = 0; index < colon; ++index)
        {
            const auto character = static_cast<unsigned char>(value[index]);
            if (!(std::isalnum(character) || character == '+' || character == '-' || character == '.'))
                return std::nullopt;
        }
        std::string scheme{value.substr(0, colon)};
        std::transform(scheme.begin(), scheme.end(), scheme.begin(), [](const unsigned char character) {
            return static_cast<char>(std::tolower(character));
        });
        if (!isAllowedUrlScheme(scheme)) return std::nullopt;
    }
    return htmlEscape(value);
}

static bool isSafeYoutubeId(const std::string_view value)
{
    return !value.empty() && value.size() <= 32 &&
           std::all_of(value.begin(), value.end(), [](const unsigned char character) {
               return std::isalnum(character) || character == '-' || character == '_';
           });
}

static bool isDecimal(const std::string_view value)
{
    return !value.empty() && std::all_of(value.begin(), value.end(), [](const unsigned char character) {
        return std::isdigit(character);
    });
}

static bool isSingleCharRepeat(const std::string_view str)
{
    if(str.empty())
        return false;
    const char ch = str[0];
    for(const auto c : str) {
        if(c != ch)
            return false;
    }
    return true;
}

static std::string urlFriendly(const std::string_view str)
{
    std::string res;
    bool last_is_dash = false;
    const std::string_view replace_with_dash = " -_";
    const std::string_view ignore_chars = ".,:;!?\"'()[]{}<>*/\\@#$%^&+=~`|";
    auto in = [](auto ch, auto set) { return set.find(ch) != std::string_view::npos; };
    for(auto ch : str) {
        if(in(ch, ignore_chars))
            continue;

        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        if(! in(ch, replace_with_dash)) {
            last_is_dash = false;
            res += ch;
            continue;
        }

        if(!last_is_dash) {
            res += '-';
            last_is_dash = true;
        }
    }
    return utils::urlEncode(res);
}

static std::string_view trim(std::string_view str, std::string_view ignore_chars) {
    auto start = str.find_first_not_of(ignore_chars);
    auto end = str.find_last_not_of(ignore_chars);
    return start == std::string_view::npos ? "" : str.substr(start, end - start + 1);
}

std::pair<std::string, std::string> dremini::render2Html(const std::string_view gmi_source, bool extended_mode)
{
    auto nodes = parseGemini(gmi_source);
    return render2Html(nodes, extended_mode);
}

std::pair<std::string, std::string> dremini::render2Html(const std::vector<GeminiASTNode>& nodes, bool extended_mode)
{
    std::string res;
    std::string title;
    bool last_is_list = false;
    bool last_is_backquote = false;
    std::map<std::string, size_t> next_heading_suffix;
    size_t total_size = std::accumulate(nodes.begin(), nodes.end(), size_t{0}, [](size_t n, auto& node) -> size_t {return n+node.text.size();});
    res.reserve(total_size);

    for(const auto& node : nodes) {
        std::string text = htmlEscape(node.text);

        if(node.type == "heading1" && title.empty())
            title = node.text;

        if(node.type != "list" && last_is_list == true)
            res += "</ul>\n";
        if(node.type != "quote" && last_is_backquote == true)
            res += "</blockquote>\n";

        if(node.type == "text") {
            if(extended_mode) {
                // all "-" or "=" and is at least 3 chars => horizontal line
                if(!text.empty() && (text[0] == '-' || text[0] == '=')
                    && text.size() >= 3 && isSingleCharRepeat(text)) {

                    res += "<hr>\n";
                    continue;
                }
                // TODO: Do we need to translate text in extended mode?
                res += "<p>"+renderPlainText(text)+"</p>\n";
            }
            else
                res += "<p>"+text+"</p>\n";
        }
        else if(node.type == "heading1" || node.type == "heading2" || node.type == "heading3")
        {
            std::string tag = "h1";
            if(node.type == "heading2")
                tag = "h2";
            else if(node.type == "heading3")
                tag = "h3";

            if(!extended_mode || tag == "h1")
                res += "<"+tag+">"+text+"</"+tag+">\n";
            else {
                std::string id = urlFriendly(text);
                auto [entry, inserted] = next_heading_suffix.try_emplace(id, 1);
                if (!inserted) {
                    std::string candidate;
                    do {
                        candidate = id + "-" + std::to_string(entry->second++);
                    } while (!next_heading_suffix.try_emplace(candidate, 1).second);
                    id = std::move(candidate);
                }
                const auto escaped_id = htmlEscape(id);
                res += "<"+tag+" id=\""+escaped_id+"\"><a href=\"#"+escaped_id+"\">"+text+"</a></"+tag+">\n";
            }
            continue;
        }
        else if(node.type == "link")
        {
            if(text.empty())
                text = htmlEscape(node.meta);
            std::string meta = node.meta;
            // Quick and dirty parameter hack
            auto n = meta.find('?');
            if(n != std::string::npos && meta.find("gemini://") != 0 && meta.find("http") != 0) {
                std::string url = meta.substr(0, n);
                std::string param = meta.substr(n+1);
                meta = url + "?query=" + param;
            }
            const auto link_target = htmlLinkTarget(meta);
            if (!link_target)
            {
                // Keep the label visible, but never create a browser-active
                // URL from an unsupported Gemtext link target.
                res += "<div class=\"link\">" + text + "</div>\n";
                continue;
            }
            if(extended_mode) {
                // If link to image. We convert it to <img> tag
                const std::array<std::string_view, 7> img_exts = {".png", ".jpg", ".webp", ".gif", ".jpeg", ".bmp", ".svg"};
                if(std::any_of(img_exts.begin(), img_exts.end(), [&meta](const std::string_view ext) { return meta.rfind(ext) != std::string::npos; })) {
                    const std::string& alt = text;
                    res += "<figure><a href=\"" + *link_target + "\"><img loading=\"lazy\" src=\"" + *link_target + "\" alt=\"" + alt + "\" title=\"Image: " + alt + "\"></a><figcaption>Image: "+alt+"</figcaption></figure>";
                    continue;
                }
                // link to audio (mp3, ogg, wav) => <audio> tag
                const std::array<std::string_view, 4> audio_exts = {".mp3", ".ogg", ".wav", ".opus"};
                if(std::any_of(audio_exts.begin(), audio_exts.end(), [&meta](const std::string_view ext) { return meta.rfind(ext) != std::string::npos; })) {
                    res += "<figure><audio preload=\"none\" controls><source src=\"" + *link_target + "\">Your browser does not support the audio element.</audio><figcaption>Audio: "+text+"</figcaption></figure>";
                    continue;
                }
                // link to video (webm, mkv, mp4) => <video> tag
                const std::array<std::string_view, 3> video_exts = {".webm", ".mkv", ".mp4"};
                if(std::any_of(video_exts.begin(), video_exts.end(), [&meta](const std::string_view ext) { return meta.rfind(ext) != std::string::npos; })) {
                    res += "<figure><video style=\"max-width: 100%;\" preload=\"none\" controls><source src=\"" + *link_target + "\">Your browser does not support the video element.</video><figcaption>Video: "+text+"</figcaption></figure>";
                    continue;
                }

                // Youtube video embed
                std::array<std::string_view, 3> youtube_url_prefixes = {"https://youtube.com/watch?v=", "https://youtu.be/", "https://www.youtube.com/watch?v="};
                std::string youtube_id;
                std::string timecode;
                auto it = std::find_if(youtube_url_prefixes.begin(), youtube_url_prefixes.end(), [&meta](const std::string_view prefix) { return meta.find(prefix) == 0; });
                if(it != youtube_url_prefixes.end()) {
                    size_t param_pos = meta.find_first_of("?&", it->size());
                    size_t id_len = param_pos != std::string::npos ? param_pos-it->size() : std::string::npos;
                    youtube_id = meta.substr(it->size(), id_len);
                    if(param_pos != std::string::npos) {
                        size_t t_pos = param_pos;
                        while(t_pos != std::string::npos) {
                            if(meta.compare(t_pos + 1, 2, "t=") == 0) {
                                size_t t_end = meta.find('&', t_pos);
                                size_t t_len = t_end != std::string::npos ? t_end-t_pos-3 : std::string::npos;
                                timecode = meta.substr(t_pos+3, t_len);
                                break;
                            }
                            t_pos = meta.find('&', t_pos + 1);
                        }
                    }
                }
                if(isSafeYoutubeId(youtube_id) && (timecode.empty() || isDecimal(timecode))) {
                    auto embed_url = "https://www.youtube.com/embed/"+youtube_id;
                    if(!timecode.empty())
                        embed_url += "?start="+timecode;
                    auto iframe = "<iframe width=\"560\" height=\"315\" src=\""+embed_url+"\" frameborder=\"0\" allow=\"accelerometer; autoplay; clipboard-write; encrypted-media; gyroscope; picture-in-picture\" allowfullscreen></iframe>";
                    res += "<figure><div class=\"ytwrapper_outer\"><div class=\"ytwrapper\">"
                        + iframe + "</div></div><figcaption>Youtube video: <a href=\""+*link_target+"\" target=\"_blank\">"+text+"</a></figcaption></figure>";
                    continue;
                }
            }
            // Open new tab if external link
            // HACK: Port TLGS's URL parser and use that to determine if external link
            bool is_external = meta.find("://") != std::string::npos;
            std::string frame_target = is_external ? "_blank" : "_self";
            res += "<div class=\"link\"><a href=\""+*link_target+"\" target=\""+frame_target+"\">"+text+"</a></div>\n";
        }
        else if(node.type == "preformatted_text") {
            if(extended_mode) {
                // detect tables and render as table
                if(node.meta == "markdown" || node.meta == "md" || node.meta.empty()) {
                    // Detect if the block contains a Markdown table
                    std::istringstream stream(text);
                    std::string line;
                    std::vector<std::vector<std::string>> table;
                    bool is_table = true;
                    while (std::getline(stream, line)) {
                        std::istringstream line_stream(line);
                        std::string cell;
                        std::vector<std::string> row;
                        while (std::getline(line_stream, cell, '|')) {
                            cell = trim(cell, " \t");
                            row.push_back(renderPlainText(cell));
                        }
                        if (!row.empty()) {
                            table.push_back(row);
                        } else {
                            is_table = false;
                            break;
                        }
                    }
                    if(table.size() <= 3) {
                        is_table = false;
                    }
                    if(table.size() > 1) {
                        const auto& delim_row = table[1];
                        for (const auto& cell : delim_row) {
                            if (cell.find_first_not_of(" \t-:=") != std::string::npos) {
                                is_table = false;
                                break;
                            }
                        }
                    }
                    if (is_table) {
                        table.erase(table.begin() + 1);
                        res += "<table>\n";
                        for (const auto& row : table) {
                            res += "<tr>";
                            for (const auto& cell : row) {
                                res += "<td>" + cell + "</td>";
                            }
                            res += "</tr>\n";
                        }
                        res += "</table>\n";
                        continue;
                    }
                }
            }
            bool meta_could_be_language = node.meta.find_first_of(" *'\"/\\()[]{};><`") == std::string::npos
                && node.meta == utils::urlEncode(node.meta) && !node.meta.empty();
            const bool has_caption = !node.meta.empty();
            if (has_caption)
            {
                res += "<figure class=\"preformatted\"><figcaption>";
                res += htmlEscape(node.meta);
                res += "</figcaption>";
            }
            if(extended_mode && meta_could_be_language) {
                res += "<pre><code class=\"language-"+htmlEscape(node.meta)+"\">"+text+"</code></pre>";
            }
            else
                res += "<pre><code>"+text+"</code></pre>";

            if (has_caption)
                res += "</figure>\n";
            else
                res += "\n";
        }
        if(node.type == "list") {
            if(last_is_list == false)
                res += "<ul>\n";
            res += "  <li>"+(extended_mode ? renderPlainText(text) : text)+"</li>\n";
            last_is_list = true;
        }
        else {
            last_is_list = false;
        }

        if(node.type == "quote")
        {
            if(last_is_backquote == false)
                res += "<blockquote>\n";
            res += (last_is_backquote ? "<br>" : "") + text;
            last_is_backquote = true;
        }
        else {
            last_is_backquote = false;
        }
    }
    if(last_is_backquote)
        res += "</blockquote>\n";
    else if(last_is_list)
        res += "</ul>\n";
    return {res, HttpViewData::htmlTranslate(title)};
}

std::string dremini::render2Markdown(const std::vector<GeminiASTNode>& ast) {
    std::string markdown;
    markdown.reserve(1024);

    // Render gemtext back to markdown
    for(const auto& node : ast) {
        if(node.type == "preformatted_text") {
            // Magic table support
            if((node.meta == "md" || node.meta == "markdown") && !markdown.empty() && !node.text.empty() && node.text.front() == '|') {
                markdown += node.text + "\n";
                continue;
            }

            markdown += "```" + node.meta + "\n";
            markdown += node.text + "\n";
            markdown += "```\n";
        }
        else if(node.type == "list") {
            markdown += "- " + node.text + "\n";
        }
        else if(node.type == "quote") {
            markdown += "> " + node.text + "\n";
        }
        else if(node.type == "link") {
            markdown += "[" + node.text + "](" + node.meta + ")\n";
        }
        else if(node.type == "heading1") {
            markdown += "# " + node.text + "\n";
        }
        else if(node.type == "heading2") {
            markdown += "## " + node.text + "\n";
        }
        else if(node.type == "heading3") {
            markdown += "### " + node.text + "\n";
        }
        else {
            // Some advanced rendering
            // Seperators
            if(node.text.size() >= 3 && (node.text.find_first_not_of("=") == std::string::npos || node.text.find_first_not_of("-") == std::string::npos)) {
                markdown += "---\n";
                continue;
            }
            markdown += node.text + "\n";
        }
    }
    return markdown;
}
