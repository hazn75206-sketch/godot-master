// SPDX-License-Identifier: MIT

#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace jasperengine::editor::support {

    struct PixelProblem {
        std::string kind;      // stable machine-readable error name
        std::string field;     // setting or file part at fault, empty when none
        std::string message;   // one sentence naming the value and the limit
        std::string fix;       // what to do instead, empty when there is nothing to do

        bool empty() const { return kind.empty(); }
    };

    enum class Verdict : uint8_t { Clean, Fixable, NeedsPerson };

    inline const char* verdictName(Verdict verdict) {
        switch (verdict) {
            case Verdict::Clean: return "clean";
            case Verdict::Fixable: return "fixable";
            case Verdict::NeedsPerson: return "needs_person";
        }
        return "clean";
    }

    inline bool parseVerdict(std::string_view text, Verdict& out) {
        for (Verdict v : { Verdict::Clean, Verdict::Fixable, Verdict::NeedsPerson }) {
            if (text == verdictName(v)) {
                out = v;
                return true;
            }
        }
        return false;
    }

    inline Verdict worse(Verdict a, Verdict b) { return a > b ? a : b; }

}
