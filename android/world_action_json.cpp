#include "world_snapshot.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ew4::world_ui {

void append_json_escaped(std::string &out, std::string_view sv) {
    out.push_back('"');
    for (unsigned char ch : sv) {
        switch (ch) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (ch < 0x20u) {
                char buf[8];
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(ch));
                out += buf;
            } else {
                out.push_back(static_cast<char>(ch));
            }
            break;
        }
    }
    out.push_back('"');
}

void append_float(std::string &out, float v) {
    char buf[32];
    if (v != v) {
        out += "0";
        return;
    }
    std::snprintf(buf, sizeof(buf), "%.5f", static_cast<double>(v));
    out += buf;
}

void append_int(std::string &out, std::int64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v));
    out += buf;
}

std::string make_action_json(bool ok, std::string_view code, std::string_view msg, std::int32_t value) {
    std::string out = "{\"ok\":";
    out += ok ? "true" : "false";
    out += ",\"code\":";
    append_json_escaped(out, code);
    out += ",\"message\":";
    append_json_escaped(out, msg);
    out += ",\"value\":";
    append_int(out, value);
    out.push_back('}');
    return out;
}

std::string serialize_peace_breakdown_json(const ew4::global::PeaceOfferBreakdown &bd, bool applied,
                                           std::string_view apply_code, std::string_view apply_msg) {
    std::string out = "{\"ok\":true,\"applied\":";
    out += (applied ? "true" : "false");
    out += ",\"apply_code\":";
    append_json_escaped(out, apply_code);
    out += ",\"apply_message\":";
    append_json_escaped(out, apply_msg);
    out += ",\"valid\":";
    out += (bd.valid ? "true" : "false");
    out += ",\"accepted\":";
    out += (bd.accepted ? "true" : "false");
    out += ",\"warscore_available\":";
    append_int(out, bd.warscore_available);
    out += ",\"total_cost\":";
    append_int(out, bd.total_cost);
    out += ",\"threat_generated\":";
    append_int(out, bd.threat_generated);
    out += ",\"ai_acceptance_margin\":";
    append_int(out, bd.ai_acceptance_margin);
    out += ",\"summary_reason\":";
    append_json_escaped(out, bd.summary_reason);
    out += ",\"pillars\":{\"p1_obj\":";
    append_int(out, bd.pillars.p1_disputed_objectives);
    out += ",\"p1_rounds\":";
    append_int(out, bd.pillars.p1_held_rounds);
    out += ",\"p2_pro\":";
    append_int(out, bd.pillars.p2_proposer_field_power);
    out += ",\"p2_rec\":";
    append_int(out, bd.pillars.p2_target_field_power);
    out += ",\"p3_pro\":";
    append_int(out, bd.pillars.p3_proposer_logistics_power);
    out += ",\"p3_rec\":";
    append_int(out, bd.pillars.p3_target_logistics_power);
    out += ",\"p4_risk\":";
    append_int(out, bd.pillars.p4_third_party_intervention_risk);
    out += ",\"intact\":";
    out += (bd.pillars.target_pillars_intact ? "true" : "false");
    out += ",\"summary_zh\":";
    append_json_escaped(out, bd.pillars.summary_zh);
    out += "},\"clauses\":[";
    for (std::size_t i = 0; i < bd.clauses.size(); ++i) {
        if (i > 0) {
            out.push_back(',');
        }
        const auto &cl = bd.clauses[i];
        out += "{\"label_zh\":";
        append_json_escaped(out, cl.label_zh);
        out += ",\"province_id\":";
        append_int(out, cl.province_id);
        out += ",\"cost\":";
        append_int(out, cl.cost);
        out += ",\"valid\":";
        out += (cl.valid ? "true" : "false");
        out += ",\"reject_reason\":";
        append_json_escaped(out, cl.reject_reason);
        out.push_back('}');
    }
    out += "]}";
    return out;
}
} // namespace ew4::world_ui
