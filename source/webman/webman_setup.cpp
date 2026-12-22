#include "webman/webman_setup.h"

#include <algorithm>
#include <cstdlib>
#include <map>

#include "core/text.h"

namespace webman {

namespace {

std::string attribute(const std::string& tag, const std::string& name) {
    size_t at = 0;
    while ((at = tag.find(name + "=", at)) != std::string::npos) {
        const bool whole = at > 0 && (tag[at - 1] == ' ' || tag[at - 1] == '"' || tag[at - 1] == '\t' || tag[at - 1] == '\n');
        at += name.size() + 1;
        if (!whole) continue;
        if (at < tag.size() && tag[at] == '"') {
            const size_t end = tag.find('"', at + 1);
            return end == std::string::npos ? "" : lib::decode_entities(tag.substr(at + 1, end - at - 1));
        }
        return tag.substr(at, tag.find_first_of(" />", at) - at);
    }
    return "";
}

std::string tidy(const std::string& text) {
    std::string out;
    for (char c : lib::decode_entities(text)) {
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        if (c == ' ' && (out.empty() || out.back() == ' ')) continue;
        out += c;
    }
    const char* const junk = " :,()|";
    const size_t from = out.find_first_not_of(junk), to = out.find_last_not_of(junk);
    return from == std::string::npos ? "" : out.substr(from, to - from + 1);
}

// Names for fields whose place in the form says too little.
const char* known_label(const std::string& name) {
    static const std::map<std::string, const char*> names = {
        {"autop", "Autoboot game"}, {"ab", "Start the autoboot game with the PS3"}, {"step", "Target temperature (C)"},
        {"mfan", "Lowest fan speed (%)"}, {"mfs", "Highest fan speed (%)"}, {"manu", "Manual fan speed (%)"},
        {"mt", "Added fan speed in games (%)"}, {"ff", "FTP port"}, {"tm", "FTP timeout"}, {"netp", "NET service port"},
        {"aip", "Allowed address"}, {"l", "Plugin language"}, {"ic", "Covers"}, {"xi", "Game info in titles"},
        {"mi", "Mount message"}, {"ms", "XMB media"}, {"rx", "Reload XMB"}, {"hurl", "Home address or folder"},
        {"usr", "Profile"}, {"fp", "Memory for the game list"}, {"mc", "Memory container"}, {"bdr", "Blu-ray region"},
        {"dvr", "DVD region"}, {"vif", "Recording video format"}, {"auf", "Recording audio format"},
        {"shh", "Offline mode"}, {"pse", "PS1 discs: ps1_netemu"}, {"psr", "PS1 discs: ps1_bios.bin"},
        {"np", "Installed games (/dev_hdd0/game)"}, {"gmi", "GAMEI folder"},
    };
    const auto it = names.find(name);
    return it == names.end() ? nullptr : it->second;
}

std::string net_label(const std::string& name) {
    const auto numbered = [&name](const char* stem) {
        return name.size() == std::string(stem).size() + 1 && lib::starts_with(name, stem) && isdigit((unsigned char)name.back());
    };
    if (!numbered("neth") && !numbered("netp") && !numbered("nd")) return "";
    const std::string n = "/net" + std::string(1, name.back());
    return n + (name[1] == 'd' ? ": use this server" : name[3] == 'h' ? ": server address" : ": server port");
}

// webMAN sets a list's value with a script: 0003, "1110", 1*"0020" or "0x"+...(1*"0003")...
void choose(SetupField& f, const std::string& script) {
    size_t from = 0;
    while (from < script.size()) {
        from = script.find_first_of("0123456789", from);
        if (from == std::string::npos) return;
        size_t to = from;
        while (to < script.size() && isdigit((unsigned char)script[to])) ++to;
        if (to - from >= 4) {
            const std::string digits = script.substr(from, to - from);
            for (const auto& o : f.options)
                if (o.first == digits) { f.value = o.first; return; }
            const long number = strtol(digits.c_str(), nullptr, 10);
            for (const auto& o : f.options)
                if (strtol(o.first.c_str(), nullptr, 0) == number) { f.value = o.first; return; }
            return;
        }
        from = to;
    }
}

}  // namespace

SetupForm parse_setup_form(const std::string& html) {
    SetupForm form;
    size_t at = html.find("<form action=\"/setup.ps3\"");
    if (at == std::string::npos) return form;
    const size_t end = html.find("</form>", at);
    std::string section = "Content", line, option, last_check;
    int select = -1, label_for = -1;
    std::map<std::string, size_t> by_id;
    const auto finish_label = [&] {
        if (label_for >= 0) {
            auto& f = form.fields[label_for];
            if (f.label.empty()) f.label = tidy(line);
            last_check = f.label;
            line.clear();
            label_for = -1;
        }
    };
    const auto finish_option = [&] {
        if (select >= 0 && !form.fields[select].options.empty() && form.fields[select].options.back().second.empty())
            form.fields[select].options.back().second = tidy(option);
        option.clear();
    };
    while (at < html.size() && at < end) {
        if (html[at] != '<') {
            (select >= 0 ? option : line) += html[at++];
            continue;
        }
        const size_t close = html.find('>', at);
        if (close == std::string::npos) return form;
        const std::string tag = html.substr(at, close - at + 1);
        at = close + 1;
        const auto is = [&tag](const char* name) {
            const size_t n = std::string(name).size();
            return tag.compare(1, n, name) == 0 && tag.size() > n + 1 && !isalnum((unsigned char)tag[n + 1]);
        };
        if (is("script") || is("style")) {
            const std::string stop = is("script") ? "</script>" : "</style>";
            const size_t to = html.find(stop, at);
            if (to == std::string::npos) return form;
            const std::string body = html.substr(at, to - at);
            at = to + stop.size();
            // Radio groups: id=1*"0003";document.getElementById("b_"+id).checked=true;
            const size_t number = body.find("id=1*\""), stem = body.find("getElementById(\""), stem_end = body.find("\"+id).checked=true");
            if (number != std::string::npos && stem != std::string::npos && stem_end != std::string::npos && stem_end > stem) {
                const std::string id = body.substr(stem + 16, stem_end - stem - 16) + std::to_string(atoi(body.c_str() + number + 6));
                for (auto& f : form.fields)
                    if (f.kind == SetupField::Radio && f.id == id) f.checked = true;
            }
            const std::string call = "getElementById(\"";
            const size_t id = body.find(call), id_end = id == std::string::npos ? id : body.find("\").value=", id);
            if (id_end != std::string::npos) {
                const auto it = by_id.find(body.substr(id + call.size(), id_end - id - call.size()));
                if (it != by_id.end()) choose(form.fields[it->second], body.substr(id_end + 9));
            }
        } else if (is("a") && tag.find("class=\"tg\"") != std::string::npos) {
            finish_label();
            const size_t to = html.find("</a>", at);
            if (to == std::string::npos) return form;
            section = tidy(html.substr(at, to - at));
            at = to + 4;
            line.clear();
        } else if (is("button")) {
            finish_label();
            const size_t to = html.find("</button>", at);
            if (to == std::string::npos) return form;
            at = to + 9;
        } else if (is("input")) {
            finish_label();
            const std::string type = attribute(tag, "type"), name = attribute(tag, "name");
            if (name.empty() || type == "button" || type == "submit") continue;
            SetupField f;
            f.name = name;
            f.id = attribute(tag, "id");
            f.value = attribute(tag, "value");
            f.section = section;
            f.secret = name == "pwd" || name == "id1" || name == "id2" || lib::starts_with(name, "vID") || lib::starts_with(name, "vPS");
            f.kind = type == "checkbox" ? SetupField::Check : type == "radio" ? SetupField::Radio
                     : type == "number" ? SetupField::Number : SetupField::Text;
            f.checked = tag.find("checked=\"checked\"") != std::string::npos;
            f.min = atoi(attribute(tag, "min").c_str());
            f.max = atoi(attribute(tag, "max").c_str());
            const char* known = known_label(name);
            f.label = known ? known : net_label(name);
            if (f.kind == SetupField::Check || f.kind == SetupField::Radio) {
                form.fields.push_back(f);
                label_for = (int)form.fields.size() - 1;
            } else {
                if (f.label.empty()) f.label = tidy(line);
                if (f.label.empty()) f.label = last_check.empty() ? name : last_check;
                form.fields.push_back(f);
            }
            line.clear();
        } else if (is("select")) {
            finish_label();
            SetupField f;
            f.kind = SetupField::Select;
            f.name = attribute(tag, "name");
            f.section = section;
            const char* known = known_label(f.name);
            f.label = known ? known : tidy(line);
            if (f.label.empty()) f.label = f.name;
            line.clear();
            form.fields.push_back(f);
            select = (int)form.fields.size() - 1;
            const auto id = attribute(tag, "id");
            if (!id.empty()) by_id[id] = form.fields.size() - 1;
        } else if (is("option") && select >= 0) {
            finish_option();
            auto& f = form.fields[select];
            f.options.push_back({attribute(tag, "value"), ""});
            if (f.options.size() == 1 || tag.find("selected") != std::string::npos) f.value = f.options.back().first;
        } else if (tag == "</select>") {
            finish_option();
            select = -1;
            line.clear();
        } else if (tag == "</label>") {
            finish_label();
        } else if (is("br") || is("td") || is("tr") || is("hr") || is("p")) {
            finish_label();
            line.clear();
            last_check.clear();
        }
    }
    const auto has = [&form](const char* name) {
        return std::any_of(form.fields.begin(), form.fields.end(), [name](const SetupField& f) { return f.name == name; });
    };
    std::map<std::string, bool> groups;
    for (const auto& f : form.fields)
        if (f.kind == SetupField::Radio) groups[f.name] |= f.checked;
    const bool chosen = std::all_of(groups.begin(), groups.end(), [](const auto& g) { return g.second; });
    form.complete = chosen && end != std::string::npos && has("u0") && has("autop") && has("neth0") && has("ic");
    return form;
}

std::string setup_query(const SetupForm& form) {
    std::string out;
    for (const auto& f : form.fields) {
        if ((f.kind == SetupField::Check || f.kind == SetupField::Radio) && !f.checked) continue;
        out += (out.empty() ? "" : "&") + f.name + "=" + lib::url_encode(f.value);
    }
    return out;
}

}  // namespace webman
