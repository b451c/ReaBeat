#include "SavedResults.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <sstream>

// Text only, no REAPER: see SavedResultsProject.cpp for the project file
namespace
{

constexpr size_t kLine = 180;       // characters, far below what REAPER reads at once
constexpr size_t kMaxNumbers = 400000;
constexpr size_t kMaxPeaks = 60000; // 10 minutes in full; 80 kB in the project file
const char kDigits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

// Independent of the system's decimal comma
template <typename T>
std::string number(T value)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(std::is_same_v<T, float> ? 9 : 17);
    out << value;
    return out.str();
}

template <typename Container>
void addNumbers(std::vector<std::string>& lines, const char* tag, const Container& values)
{
    std::string line;
    for (const auto v : values)
    {
        const auto text = number(v);
        if (!line.empty() && line.size() + text.size() >= kLine)
        {
            lines.push_back(line);
            line.clear();
        }
        line += (line.empty() ? std::string(tag) : std::string()) + " " + text;
    }
    if (!line.empty())
        lines.push_back(line);
}

std::string base64(const std::vector<unsigned char>& bytes)
{
    std::string out;
    for (size_t i = 0; i < bytes.size(); i += 3)
    {
        const size_t n = std::min<size_t>(3, bytes.size() - i);
        const unsigned v = static_cast<unsigned>(bytes[i] << 16) | (n > 1 ? static_cast<unsigned>(bytes[i + 1] << 8) : 0u)
                         | (n > 2 ? bytes[i + 2] : 0u);
        for (size_t k = 0; k < n + 1; ++k)
            out += kDigits[(v >> (18 - 6 * k)) & 63];
    }
    return out;
}

bool readNumbers(std::istringstream& in, std::vector<double>& out)
{
    for (std::string word; in >> word;)
    {
        std::istringstream one(word);
        one.imbue(std::locale::classic());
        double v = 0;
        if (!(one >> v) || !one.eof() || !std::isfinite(v) || out.size() >= kMaxNumbers)
            return false;
        out.push_back(v);
    }
    return true;
}

void addText(std::vector<std::string>& lines, const char* tag, std::string text)
{
    std::replace_if(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 32; }, ' ');
    if (!text.empty())
        lines.push_back(std::string(tag) + " " + text);
}

std::vector<float> toFloats(const std::vector<double>& values) { return {values.begin(), values.end()}; }

} // namespace

std::vector<std::string> SavedResults::encode(const SavedResult& r)
{
    const auto& d = r.detection;
    std::vector<std::string> lines;
    addNumbers(lines, "VERSION", std::vector<double>{1});
    addNumbers(lines, "RESULT", std::vector<double>{d.tempo, static_cast<double>(d.timeSigNum), static_cast<double>(d.timeSigDenom),
        d.confidence, d.from, d.to});
    addNumbers(lines, "USER", std::vector<double>{r.sourceLength, r.tempo, static_cast<double>(r.meterId),
        static_cast<double>(r.autoTimeSigNum), static_cast<double>(r.autoTimeSigDenom), r.edited ? 1.0 : 0.0});
    addNumbers(lines, "SHOWN", std::vector<double>{r.shownFrom, r.shownTo, r.shownFor[0], r.shownFor[1], r.shownFor[2]});
    addNumbers(lines, "BEATS", d.beats);
    addNumbers(lines, "BARS", d.downbeats);
    if (r.autoDownbeats != d.downbeats)
        addNumbers(lines, "AUTOBARS", r.autoDownbeats);
    addText(lines, "NAME", r.name);
    addText(lines, "WARNING", d.warning);
    addText(lines, "PEAKSOF", r.peaksOf);
    const float top = d.peaks.empty() || !r.peaksOf.empty() ? 0.0f : *std::max_element(d.peaks.begin(), d.peaks.end());
    if (top > 0)
    {
        // The square root keeps the quiet places apart
        std::vector<unsigned char> bytes;
        const size_t step = 1 + d.peaks.size() / kMaxPeaks;
        for (size_t i = 0; i < d.peaks.size(); i += step)
        {
            const float p = *std::max_element(d.peaks.begin() + static_cast<std::ptrdiff_t>(i),
                                              d.peaks.begin() + static_cast<std::ptrdiff_t>(std::min(i + step, d.peaks.size())));
            bytes.push_back(static_cast<unsigned char>(std::lround(255 * std::sqrt(std::clamp(p / top, 0.0f, 1.0f)))));
        }
        addNumbers(lines, "TOP", std::vector<double>{top, static_cast<double>(d.peaks.size()), static_cast<double>(step)});
        const auto text = base64(bytes);
        for (size_t i = 0; i < text.size(); i += kLine)
            lines.push_back("PEAKS " + text.substr(i, kLine));
    }
    return lines;
}

bool SavedResults::decode(const std::vector<std::string>& lines, SavedResult& out)
{
    SavedResult r;
    auto& d = r.detection;
    std::map<std::string, std::vector<double>> numbers;
    std::string peaks;
    for (const auto& line : lines)
    {
        std::istringstream in(line);
        std::string tag;
        if (!(in >> tag))
            continue;
        if (tag == "WARNING" || tag == "NAME" || tag == "PEAKSOF")
        {
            const auto text = line.substr(std::min(line.size(), line.find(tag) + tag.size() + 1));
            (tag == "NAME" ? r.name : tag == "WARNING" ? d.warning : r.peaksOf) = text;
        }
        else if (tag == "PEAKS")
        {
            std::string text;
            in >> text;
            peaks += text;
        }
        else if (!readNumbers(in, numbers[tag]))
            return false;
    }
    const auto &version = numbers["VERSION"], &result = numbers["RESULT"], &user = numbers["USER"], &shown = numbers["SHOWN"];
    if (version.size() != 1 || version[0] != 1 || result.size() != 6 || user.size() != 6 || shown.size() != 5)
        return false;

    auto meter = [](double v) { return v >= 1 && v <= 64 ? static_cast<int>(v) : 4; };
    d.tempo = static_cast<float>(result[0]);
    d.timeSigNum = meter(result[1]);
    d.timeSigDenom = meter(result[2]);
    d.confidence = static_cast<float>(result[3]);
    d.from = static_cast<float>(result[4]);
    d.to = static_cast<float>(result[5]);
    r.sourceLength = user[0];
    r.tempo = user[1];
    r.meterId = user[2] >= 1 && user[2] <= 100 ? static_cast<int>(user[2]) : 1;
    r.autoTimeSigNum = meter(user[3]);
    r.autoTimeSigDenom = meter(user[4]);
    r.edited = user[5] != 0;
    r.shownFrom = shown[0];
    r.shownTo = shown[1];
    r.shownFor = {shown[2], shown[3], shown[4]};
    d.beats = toFloats(numbers["BEATS"]);
    d.downbeats = toFloats(numbers["BARS"]);
    r.autoDownbeats = numbers.count("AUTOBARS") ? toFloats(numbers["AUTOBARS"]) : d.downbeats;
    for (const auto* times : {&d.beats, &d.downbeats, &r.autoDownbeats})
        if (!std::is_sorted(times->begin(), times->end()))
            return false;
    if (d.beats.empty() || !(d.tempo > 0) || !(d.to > d.from))
        return false;

    if (const auto& top = numbers["TOP"]; !top.empty() || !peaks.empty())
    {
        if (top.size() != 3 || !(top[0] > 0) || !(top[1] >= 1 && top[1] < 1e8) || !(top[2] >= 1 && top[2] < 1e6))
            return false;
        const auto count = static_cast<size_t>(top[1]);
        const auto step = static_cast<size_t>(top[2]);
        const size_t kept = (count + step - 1) / step;
        if (peaks.size() != (kept * 4 + 2) / 3)
            return false;
        unsigned bits = 0;
        int have = 0;
        for (char c : peaks)
        {
            const char* at = std::strchr(kDigits, c);
            if (!at || c == 0)
                return false;
            bits = (bits << 6) | static_cast<unsigned>(at - kDigits);
            have += 6;
            if (have >= 8)
            {
                have -= 8;
                const double v = ((bits >> have) & 255) / 255.0;
                d.peaks.insert(d.peaks.end(), step, static_cast<float>(v * v * top[0]));
            }
        }
        d.peaks.resize(count);
    }
    out = std::move(r);
    return true;
}
