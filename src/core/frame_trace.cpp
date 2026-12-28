#include "velocity/frame_trace.h"
#include "velocity/platform.h"

#include <cctype>
#include <cmath>
#include <sys/stat.h>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace velocity {
namespace {

std::vector<double> parse_json_number_array(const std::string& text, const std::string& key) {
    std::vector<double> out;
    std::string needle = "\"" + key + "\"";
    size_t pos = text.find(needle);
    if (pos == std::string::npos) return out;
    size_t lb = text.find('[', pos + needle.size());
    if (lb == std::string::npos) return out;
    size_t rb = text.find(']', lb);
    if (rb == std::string::npos) return out;
    std::string body = text.substr(lb + 1, rb - lb - 1);
    size_t i = 0;
    while (i < body.size()) {
        while (i < body.size() && (std::isspace(static_cast<unsigned char>(body[i])) || body[i] == ',')) ++i;
        if (i >= body.size()) break;
        char* end = nullptr;
        double v = std::strtod(body.c_str() + i, &end);
        if (end == body.c_str() + i) break;
        if (std::isfinite(v)) out.push_back(v);
        i = static_cast<size_t>(end - body.c_str());
    }
    return out;
}

} // namespace

FrameTrace parse_frame_trace_text(const std::string& text) {
    FrameTrace t;
    // Detect JSON by first non-whitespace character.
    size_t first = 0;
    while (first < text.size() && std::isspace(static_cast<unsigned char>(text[first]))) ++first;
    if (first < text.size() && text[first] == '{') {
        t.format = "json";
        t.frame_ms = parse_json_number_array(text, "intervals_ms");
        if (t.frame_ms.empty()) {
            t.frame_ms = parse_json_number_array(text, "present_intervals_ms");
        }
        t.submit_ms = parse_json_number_array(text, "submit_ms");
        t.gpu_ms = parse_json_number_array(text, "gpu_ms");
        t.present_ms = parse_json_number_array(text, "present_ms");
        t.wait_ms = parse_json_number_array(text, "wait_ms");
        return t;
    }

    t.format = "csv";
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string trimmed = trim_copy(line);
        if (trimmed.empty() || trimmed[0] == '#') continue;
        size_t comma = trimmed.find(',');
        if (comma == std::string::npos) {
            double v = 0.0;
            if (parse_double(trimmed, v)) {
                t.frame_ms.push_back(v); // plain numeric line: milliseconds
            } else {
                ++t.invalid_lines;
            }
            continue;
        }
        std::string category = trim_copy(trimmed.substr(0, comma));
        std::string value = trim_copy(trimmed.substr(comma + 1));
        double ns = 0.0;
        if (!parse_double(value, ns) || !std::isfinite(ns) || ns < 0.0) {
            ++t.invalid_lines;
            continue;
        }
        double ms = ns / 1e6;
        if (category == "frame") t.frame_ms.push_back(ms);
        else if (category == "submit") t.submit_ms.push_back(ms);
        else if (category == "gpu") t.gpu_ms.push_back(ms);
        else if (category == "present") t.present_ms.push_back(ms);
        else if (category == "wait") t.wait_ms.push_back(ms);
        else ++t.invalid_lines;
    }
    return t;
}

bool load_frame_trace_file(const std::string& path, FrameTrace& out, std::string& error) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) {
        error = "cannot open frame trace: " + path;
        return false;
    }
    const uint64_t kMaxTraceBytes = 64ULL * 1024ULL * 1024ULL;
    if (static_cast<uint64_t>(st.st_size) > kMaxTraceBytes) {
        error = "frame trace exceeds 64 MiB limit: " + path;
        return false;
    }
    std::ifstream in(path);
    if (!in) {
        error = "cannot open frame trace: " + path;
        return false;
    }
    std::ostringstream buf;
    buf << in.rdbuf();
    out = parse_frame_trace_text(buf.str());
    if (out.frame_ms.empty() && out.submit_ms.empty() && out.gpu_ms.empty() &&
        out.present_ms.empty() && out.wait_ms.empty()) {
        error = "no valid samples found in trace";
        return false;
    }
    return true;
}

FrameAnalysis analyze_frame_trace(const FrameTrace& trace) {
    FrameAnalysis a;
    a.frame = compute_frame_stats(trace.frame_ms);
    a.submit = compute_frame_stats(trace.submit_ms);
    a.gpu = compute_frame_stats(trace.gpu_ms);
    a.present = compute_frame_stats(trace.present_ms);
    a.wait = compute_frame_stats(trace.wait_ms);
    for (double v : trace.wait_ms) a.wait_total_ms += v;
    a.has_gpu = !trace.gpu_ms.empty();
    a.invalid_lines = trace.invalid_lines;
    return a;
}

std::string frame_analysis_to_text(const FrameAnalysis& a) {
    std::ostringstream o;
    o << "Frame-time analysis\n";
    o << "  note: categories are reported only when present in the trace; GPU execution and\n"
      << "        presentation are not inferred from frame intervals.\n";
    if (a.frame.sample_count > 0) {
        o << "\n[frame intervals]\n" << frame_stats_to_text(a.frame);
    }
    if (a.submit.sample_count > 0) {
        o << "\n[CPU submission]\n" << frame_stats_to_text(a.submit);
    }
    if (a.present.sample_count > 0) {
        o << "\n[presentation calls]\n" << frame_stats_to_text(a.present);
    }
    if (a.has_gpu) {
        o << "\n[GPU execution]\n" << frame_stats_to_text(a.gpu);
    }
    if (a.wait.sample_count > 0) {
        o << "\n[synchronization waits (CPU-side)]\n" << frame_stats_to_text(a.wait);
        o << "total_wait_ms: " << format_double(a.wait_total_ms, 3) << "\n";
    }
    if (a.invalid_lines > 0) {
        o << "\ninvalid_lines: " << a.invalid_lines << "\n";
    }
    return o.str();
}

} // namespace velocity
