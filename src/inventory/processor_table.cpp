#include "processor_table.h"

#include "cpu_arch_table.h"

#include "../platform/app_paths.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace ludoris::inventory {

namespace {

constexpr std::string_view kHeader =
    "vendor,model,family,codename,microarchitecture,launch,socket,cores,threads,p_cores,e_cores,ccds,base_ghz,boost_ghz,"
    "l2_mb,l3_mb,x3d,rated_power_w,turbo_power_w,max_temp_c,memory_type,memory_mts,memory_channels,pcie_gen,pcie_lanes,"
    "igpu,unlocked,source";

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::vector<std::string> split(std::string_view line) {
    std::vector<std::string> fields(1);
    bool quoted = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c != '"') fields.back() += c;
            else if (i + 1 < line.size() && line[i + 1] == '"') fields.back() += line[++i];
            else quoted = false;
        } else if (c == '"') quoted = true;
        else if (c == ',') fields.emplace_back();
        else fields.back() += c;
    }
    return fields;
}

template <class T>
bool number(const std::string& text, std::optional<T>& out, T low, T high) {
    if (text.empty()) return true;
    T value{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value < low || value > high) return false;
    out = value;
    return true;
}

// The name of the field that is wrong; empty when the row is good.
std::string readRow(const std::vector<std::string>& f, ProcessorSpec& p) {
    if (f.size() != 28) return "the number of fields";
    p.vendor = f[0];
    p.model = f[1];
    p.family = f[2];
    p.codename = f[3];
    p.microarchitecture = f[4];
    p.launch = f[5];
    p.socket = f[6];
    if (p.vendor != "AMD" && p.vendor != "Intel") return "vendor";
    if (p.model.empty()) return "model";
    if (p.family.empty()) return "family";
    if (!number(f[7], p.cores, 1, 512) || !p.cores) return "cores";
    if (!number(f[8], p.threads, *p.cores, *p.cores * 4)) return "threads";
    if (!number(f[9], p.performanceCores, 0, 512)) return "p_cores";
    if (!number(f[10], p.efficiencyCores, 0, 512)) return "e_cores";
    if (!number(f[11], p.ccds, 1, 32)) return "ccds";
    if (!number(f[12], p.baseGhz, 0.1, 7.0)) return "base_ghz";
    if (!number(f[13], p.boostGhz, 0.1, 7.0) || (p.baseGhz && p.boostGhz && *p.boostGhz < *p.baseGhz)) return "boost_ghz";
    if (!number(f[14], p.l2Mb, 0.0, 1024.0)) return "l2_mb";
    if (!number(f[15], p.l3Mb, 0.0, 2048.0)) return "l3_mb";
    if (f[16] != "0" && f[16] != "1" && !f[16].empty()) return "x3d";
    p.x3d = f[16] == "1";
    if (!number(f[17], p.ratedPowerW, 1, 1000)) return "rated_power_w";
    if (!number(f[18], p.turboPowerW, 1, 1000)) return "turbo_power_w";
    if (!number(f[19], p.maxTempC, 50, 115)) return "max_temp_c";
    p.memoryType = f[20];
    if (!number(f[21], p.memoryMts, 100, 20000)) return "memory_mts";
    if (!number(f[22], p.memoryChannels, 1, 16)) return "memory_channels";
    if (!number(f[23], p.pcieGen, 1, 7)) return "pcie_gen";
    if (!number(f[24], p.pcieLanes, 1, 256)) return "pcie_lanes";
    p.integratedGraphics = f[25];
    if (f[26] != "0" && f[26] != "1" && !f[26].empty()) return "unlocked";
    if (!f[26].empty()) p.unlocked = f[26] == "1";
    p.source = f[27];
    if (p.source.empty()) return "source";
    return {};
}

// The table names a generation; cpu_arch_table names what CPUID can tell. Some model numbers cover two generations.
bool compatible(std::string_view row, std::string_view cpuid) {
    const auto plain = lower(cpuid.substr(0, cpuid.find(" (")));
    const auto name = lower(row);
    if (name == plain) return true;
    static constexpr std::pair<std::string_view, std::string_view> kSame[] = {
        {"skylake-x", "skylake-x / cascade lake"}, {"cascade lake", "skylake-x / cascade lake"},
        {"alder lake", "raptor lake"},             {"raptor lake", "alder lake"},
        {"sapphire rapids", "emerald rapids"},     {"emerald rapids", "sapphire rapids"},
        // One code name, "Skylake", covers desktop parts and the X-series; one, "Turin", covers Zen 5 and Zen 5c.
        {"skylake", "skylake-x / cascade lake"},   {"zen 5", "zen 5c"},
    };
    return std::any_of(std::begin(kSame), std::end(kSame), [&](const auto& p) { return p.first == name && p.second == plain; });
}

}  // namespace

ProcessorTable parseProcessorTable(std::string_view csv) {
    ProcessorTable table;
    std::set<std::string> names;
    bool headed = false;
    int line = 0;
    const auto refuse = [&](const std::string& why) {
        table.rows.clear();
        table.problem = "line " + std::to_string(line) + ": " + why;
        return table;
    };
    for (std::size_t at = 0; at < csv.size();) {
        auto end = csv.find('\n', at);
        if (end == std::string_view::npos) end = csv.size();
        auto text = csv.substr(at, end - at);
        at = end + 1;
        ++line;
        if (!text.empty() && text.back() == '\r') text.remove_suffix(1);
        if (text.empty()) continue;
        if (text.front() == '#') {
            constexpr std::string_view kGenerated = "# generated: ";
            if (text.starts_with(kGenerated)) table.generated = std::string(text.substr(kGenerated.size()));
            continue;
        }
        if (!headed) {
            if (text != kHeader) return refuse("unexpected column names");
            headed = true;
            continue;
        }
        ProcessorSpec p;
        if (const auto wrong = readRow(split(text), p); !wrong.empty()) return refuse(wrong + " is missing or out of range");
        if (!names.insert(lower(p.model)).second) return refuse("the model " + p.model + " is listed twice");
        table.rows.push_back(std::move(p));
    }
    if (table.rows.empty()) table.problem = "the table has no rows";
    return table;
}

ProcessorTable loadProcessorTable(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        ProcessorTable table;
        table.problem = "the processor table is missing";
        return table;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return parseProcessorTable(text.str());
}

const ProcessorTable& shippedProcessorTable() {
    static const ProcessorTable table = loadProcessorTable(executableDirectory() / "data" / "processors.csv");
    return table;
}

std::string processorModelName(std::string_view brand) {
    std::string text = lower(brand.substr(0, brand.find('\0')));
    for (const char* mark : {"(r)", "(tm)"})
        for (auto at = text.find(mark); at != std::string::npos; at = text.find(mark)) {
            const auto end = at + std::string_view(mark).size();
            text.replace(at, end - at, end < text.size() && text[end] == '-' ? "" : " ");   // "FX(tm)-8350"
        }
    // What follows these is not part of the name.
    for (const char* tail : {" with ", " w/ ", " radeon ", " cpu @", " @ "})
        if (const auto at = text.find(tail); at != std::string::npos) text.erase(at);

    std::vector<std::string> words;
    std::istringstream in(text);
    for (std::string word; in >> word;) words.push_back(word);
    const auto ordinal = [](const std::string& w) {
        return w.size() > 2 && std::isdigit(static_cast<unsigned char>(w[0])) &&
               (w.ends_with("th") || w.ends_with("st") || w.ends_with("nd") || w.ends_with("rd"));
    };
    std::string out;
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto& w = words[i];
        if (w == "amd" || w == "intel" || w == "processor" || w == "cpu" || w == "apu") continue;
        if (w.ends_with("-core") || w.ends_with("-cores")) continue;         // "16-core", "64-cores"
        if (ordinal(w) && i + 1 < words.size() && words[i + 1] == "gen") {  // "13th gen"
            ++i;
            continue;
        }
        // The first Core generation writes "i7 CPU 920" for the i7-920.
        const bool number = std::isdigit(static_cast<unsigned char>(w[0])) != 0;
        const bool afterTier = out.ends_with(" i3") || out.ends_with(" i5") || out.ends_with(" i7") || out.ends_with(" i9");
        if (!out.empty()) out += number && afterTier ? '-' : ' ';
        out += w;
    }
    if (out.ends_with(" 0")) out.erase(out.size() - 2);                       // "Xeon CPU E5-1650 0"
    return out;
}

ProcessorMatch matchProcessor(const ProcessorTable& table, const CpuInfo& cpu) {
    ProcessorMatch match;
    if (!table.problem.empty()) {
        match.reason = table.problem;
        return match;
    }
    const auto name = processorModelName(cpu.brand);
    const auto row = std::find_if(table.rows.begin(), table.rows.end(), [&](const ProcessorSpec& p) { return lower(p.model) == name; });
    if (name.empty() || row == table.rows.end()) {
        match.reason = "this processor is not in the table";
        return match;
    }
    const auto cpuid = lookupMicroarchitecture(cpu.vendor, cpu.family, cpu.model);
    if (cpuid && !row->microarchitecture.empty() && !compatible(row->microarchitecture, *cpuid)) {
        match.reason = "the processor's name says " + row->microarchitecture + " but its identification number says " + *cpuid;
        return match;
    }
    match.spec = *row;
    return match;
}

}  // namespace ludoris::inventory
