#pragma once
// webMAN MOD's own settings, read from its /setup.ps3 form. The form is read as it comes, so options another
// webMAN version adds or drops still work.
#include <string>
#include <utility>
#include <vector>

namespace webman {

struct SetupField {
    enum Kind { Check, Radio, Text, Number, Select };
    Kind kind = Text;
    std::string name, id, value, label, section;
    bool checked = false;  // Check and Radio
    int min = 0, max = 0;  // Number
    std::vector<std::pair<std::string, std::string>> options;  // Select: value, shown text
    // The console's identity and the password: sent back as they came, never shown.
    bool secret = false;
};

struct SetupForm {
    std::vector<SetupField> fields;
    // The whole form arrived. webMAN first clears every setting it is not sent, so only a complete form may be saved.
    bool complete = false;
};

SetupForm parse_setup_form(const std::string& html);
// The query a browser would send for the form.
std::string setup_query(const SetupForm& form);

}  // namespace webman
