"""Builds data/processors.csv from a processor specification workbook (development-time tool, no network).

Run through update.ps1. Standard library only; run with `python -I`. The workbook is data: its cells are read,
never executed. Nothing is filled in from memory: a value the workbook does not give stays blank.

The workbook is expected to have one sheet of processors, first, with the column names used below.
"""

import argparse
import collections
import csv
import io
import re
import xml.etree.ElementTree as ET
import zipfile

COLUMNS = ("vendor,model,family,codename,microarchitecture,launch,socket,cores,threads,p_cores,e_cores,ccds,"
           "base_ghz,boost_ghz,l2_mb,l3_mb,x3d,rated_power_w,turbo_power_w,max_temp_c,memory_type,memory_mts,"
           "memory_channels,pcie_gen,pcie_lanes,igpu,unlocked,source").split(",")

NEEDED = ["Manufacturer", "CPU Name", "Brand / Line", "Product Family", "Codename", "Launch Date", "Launch Year",
          "Socket", "Total Cores", "P-cores", "E-cores", "Total Threads", "Base Clock (GHz)", "Max Boost Clock (GHz)",
          "L2 Cache (MB)", "L3 / Last-Level Cache (MB)", "TDP / Base Power (W)", "Max Turbo Power (W)",
          "Max Temp (TjMax / Tcase)", "Memory Types", "Max Memory Speed", "Memory Channels", "PCIe Version",
          "PCIe Lanes", "Integrated Graphics", "Unlocked / Overclockable", "Data Source"]

# The same ranges the program accepts (src/inventory/processor_table.cpp). A value outside one is blanked.
RANGES = {
    "cores": (1, 512), "p_cores": (0, 512), "e_cores": (0, 512), "base_ghz": (0.1, 7.0), "boost_ghz": (0.1, 7.0),
    "l2_mb": (0, 1024), "l3_mb": (0, 2048), "rated_power_w": (1, 1000), "turbo_power_w": (1, 1000),
    "max_temp_c": (50, 115), "memory_mts": (100, 20000), "memory_channels": (1, 16), "pcie_gen": (1, 7),
    "pcie_lanes": (1, 256),
}

# Intel chips older than these have no level-3 cache; the workbook puts their level-2 size in the level-3 column.
NO_L3 = {"allendale", "cedarmill", "cedarview", "centerton", "clovertown", "conroe", "coppermine", "dempsey",
         "diamondville", "kentsfield", "nocona", "northwood", "pineview", "prescott", "presler", "prestonia",
         "smithfield", "sossaman", "tualatin", "wolfdale", "wolfdale-cl", "wolfdale-dp", "woodcrest", "yorkfield",
         "yorkfield-cl", "harpertown"}

# Code name to the architecture names cpu_arch_table uses. A code name that is not here says nothing about the
# identification number, so no contradiction can be found for it.
AMD_ARCHITECTURE = {
    "Zen": ["summit ridge", "raven ridge", "naples", "dali", "pollock", "whitehaven"],
    "Zen+": ["pinnacle ridge", "picasso", "colfax"],
    "Zen 2": ["matisse", "renoir", "rome", "castle peak", "lucienne", "mendocino", "zen 2"],
    "Zen 3": ["vermeer", "cezanne", "milan", "milan-x", "chagall pro", "barcelo", "barcelo r", "zen 3"],
    "Zen 3+": ["rembrandt", "rembrandt r"],
    "Zen 4": ["raphael", "phoenix", "hawk point", "genoa", "genoa-x", "bergamo", "siena", "storm peak", "dragon range"],
    "Zen 5": ["granite ridge", "turin", "shimada peak", "strix point", "strix halo", "krackan point", "gorgon point",
              "gorgon halo", "fire range"],
}
INTEL_ARCHITECTURE = [  # (code name prefix, architecture); the first that fits wins
    ("sandy bridge e", "Sandy Bridge-E"), ("sandy bridge-e", "Sandy Bridge-E"), ("sandy bridge", "Sandy Bridge"),
    ("ivy bridge", "Ivy Bridge"), ("haswell", "Haswell"), ("devil's canyon", "Haswell"), ("crystal well", "Haswell"),
    ("broadwell", "Broadwell"), ("skylake-sp", "Skylake-X"), ("skylake-w", "Skylake-X"), ("skylake-d", "Skylake-X"),
    ("skylake", "Skylake"), ("kaby lake", "Kaby Lake"), ("coffee lake", "Coffee Lake"), ("comet lake", "Comet Lake"),
    ("cascade lake", "Cascade Lake"), ("cooper lake", "Cascade Lake"), ("ice lake", "Ice Lake"),
    ("tiger lake", "Tiger Lake"), ("rocket lake", "Rocket Lake"), ("alder lake", "Alder Lake"),
    ("raptor lake", "Raptor Lake"), ("bartlett lake", "Raptor Lake"), ("meteor lake", "Meteor Lake"),
    ("arrow lake", "Arrow Lake"), ("sapphire rapids", "Sapphire Rapids"), ("emerald rapids", "Emerald Rapids"),
    ("granite rapids", "Granite Rapids"),
]

NS = "{http://schemas.openxmlformats.org/spreadsheetml/2006/main}"
REL = "{http://schemas.openxmlformats.org/officeDocument/2006/relationships}"


def column_index(reference):
    n = 0
    for ch in re.match(r"[A-Z]+", reference).group(0):
        n = n * 26 + ord(ch) - 64
    return n - 1


def first_sheet(path):
    """The first sheet's rows as lists of str, int, float or None."""
    with zipfile.ZipFile(path) as book:
        shared = []
        if "xl/sharedStrings.xml" in book.namelist():
            for item in ET.fromstring(book.read("xl/sharedStrings.xml")).findall(NS + "si"):
                shared.append("".join(t.text or "" for t in item.iter(NS + "t")))
        targets = {r.get("Id"): r.get("Target") for r in ET.fromstring(book.read("xl/_rels/workbook.xml.rels"))}
        sheet = ET.fromstring(book.read("xl/workbook.xml")).find(NS + "sheets")[0]
        target = targets[sheet.get(REL + "id")].lstrip("/")
        if not target.startswith("xl/"):
            target = "xl/" + target
        rows = []
        for row in ET.fromstring(book.read(target)).iter(NS + "row"):
            cells = []
            for cell in row.findall(NS + "c"):
                at = column_index(cell.get("r"))
                cells.extend([None] * (at + 1 - len(cells)))
                kind, value = cell.get("t"), cell.find(NS + "v")
                if kind == "inlineStr":
                    cells[at] = "".join(t.text or "" for t in cell.iter(NS + "t"))
                elif value is None:
                    continue
                elif kind == "s":
                    cells[at] = shared[int(value.text)]
                elif kind in ("str", "e"):
                    cells[at] = value.text
                else:
                    number = float(value.text)
                    cells[at] = int(number) if number.is_integer() else number
            rows.append(cells)
        return rows


def clean(value):
    if value is None:
        return ""
    return " ".join(re.sub("[\u00ae\u2122\ufffd\u200b]", " ", str(value)).split())


def models_of(name):
    """The model names in a "CPU Name" cell, written as a processor reports itself, without vendor or marketing words."""
    text = clean(name)
    text = re.sub(r"\((?:OEM Only|TM|R)\)", "", text, flags=re.I)
    text = re.sub(r"\s+(?:with|w/|supporting)\s.*$", "", text)
    text = re.sub(r"\s*\([^)]*\)\s*includes Optane Memory$", "", text)  # "Core i5+8400 (...) includes Optane Memory"
    text = re.sub(r"\s*\(\d+W\)$", "", text)
    text = re.sub(r"\s+(?:Dual Edition|X-series|Extreme Edition|Microsoft Surface Edition|Mobile)$", "", text)
    words = [w for w in text.split() if w.lower() not in ("amd", "intel", "processor", "cpu", "apu")]
    text = " ".join(words)
    both = re.match(r"^(.*?)(\d+)([A-Z]?)/(\d+[A-Z]?)$", text)  # "Pentium 4 505/505J"
    if both:
        return [both.group(1) + both.group(2) + both.group(3), both.group(1) + both.group(4)]
    return [text]


def architecture(vendor, codename):
    name = re.sub(r"\s+am5$", "", codename.lower())
    if vendor == "AMD":
        return next((arch for arch, names in AMD_ARCHITECTURE.items() if name in names), "")
    return next((arch for prefix, arch in INTEL_ARCHITECTURE if name.startswith(prefix)), "")


def number(value):
    if isinstance(value, (int, float)):
        return value
    found = re.match(r"^\s*(\d+(?:\.\d+)?)\s*$", clean(value))
    return float(found.group(1)) if found else ""


def whole(value):
    n = number(value)
    return "" if n == "" else int(round(n))


def junction_limit(get):
    """The highest temperature the chip itself may reach. A case temperature (Tcase) is a different thing."""
    for column in ("Intel: TJUNCTION", "Intel: Max Operating Temperature", "AMD: Max. Operating Temperature (Tjmax)"):
        found = re.match(r"^\s*(\d+(?:\.\d+)?)", clean(get(column)))
        if found:
            return int(round(float(found.group(1))))
    found = re.match(r"^Tj\s*(\d+(?:\.\d+)?)", clean(get("Max Temp (TjMax / Tcase)")))
    return int(round(float(found.group(1)))) if found else ""


def memory(get):
    """The newest memory kind listed and its highest official speed."""
    kinds = clean(get("Memory Types"))
    if not kinds:
        kinds = clean(get("AMD: System Memory Type"))
    marks = list(re.finditer(r"(LP)?DDR(\d)", kinds, flags=re.I))
    if not marks:
        return "", ""
    plain = [m for m in marks if not m.group(1)] or marks
    best = max(int(m.group(2)) for m in plain)
    low_power = plain[0].group(1) is not None
    speeds = []
    for i, mark in enumerate(marks):
        if int(mark.group(2)) != best or (mark.group(1) is not None) != low_power:
            continue
        segment = kinds[mark.end():marks[i + 1].start() if i + 1 < len(marks) else len(kinds)]
        speeds += [int(s) for s in re.findall(r"(?<![\d.])\d{3,5}(?![\d.])", segment) if int(s) % 1000 != 256]
    for column in ("Max Memory Speed", "AMD: System Memory Specification"):
        stated = re.match(r"^(?:Up to\s*)?(\d{3,5})\s*(?:MT/s|MHz)$", clean(get(column)), flags=re.I)
        if stated:
            speeds = [int(stated.group(1))]
            break
    return ("LP" if low_power else "") + "DDR%d" % best, max(speeds) if speeds else ""


def pcie_generation(value):
    text = re.sub(r"x\s*\d+", " ", clean(value), flags=re.I)  # "3.0 x8"
    found = [int(g) for g in re.findall(r"(?<![\d.])([1-7])(?:\.\d)?(?![\d])", text)]
    return max(found) if found else ""


MONTHS = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"]


def launch(date, year):
    text = clean(date)
    if "planned" in text:
        return ""
    found = re.match(r"^Q([1-4])\s*'?\s*(\d{4}|\d{2})$", text)
    if found:
        y = found.group(2)
        y = y if len(y) == 4 else ("19" if y > "90" else "20") + y
        return "Q%s %s" % (found.group(1), y)
    found = re.match(r"^(\d{1,2})/(?:\d{1,2}/)?((?:19|20)\d\d)$", text)  # month first
    if found and 1 <= int(found.group(1)) <= 12:
        return "Q%d %s" % ((int(found.group(1)) - 1) // 3 + 1, found.group(2))
    found = re.search(r"\b(%s)[a-z]*\.?\s+(?:\d{1,2},?\s+)?((?:19|20)\d\d)\b" % "|".join(MONTHS), text, flags=re.I)
    if found:
        return "Q%d %s" % (MONTHS.index(found.group(1).lower()) // 3 + 1, found.group(2))
    return clean(year)


def source_of(text):
    for start, name in (("Intel ARK", "Intel ARK"), ("AMD product", "AMD specifications"),
                        ("Wikipedia", "Wikipedia (CC BY-SA 4.0)"), ("BuildCores", "BuildCores OpenDB")):
        if text.startswith(start):
            return name
    return text


def read_rows(path, notes):
    sheet = first_sheet(path)
    header = [clean(h) for h in sheet[0]]
    at = {}
    for i, name in enumerate(header):
        at.setdefault(name, i)
    missing = [n for n in NEEDED if n not in at]
    if missing:
        raise SystemExit("The workbook's first sheet has no column named: " + ", ".join(missing))

    rows = []
    for cells in sheet[1:]:
        def get(name):
            i = at.get(name)
            return cells[i] if i is not None and i < len(cells) else None

        vendor = clean(get("Manufacturer"))
        if vendor not in ("AMD", "Intel"):
            notes["left out: the manufacturer is neither AMD nor Intel"].append(clean(get("CPU Name")))
            continue
        if clean(get("Brand / Line")) == "Pentium III":
            notes["left out: not a 64-bit processor"].append(clean(get("CPU Name")))
            continue
        name = clean(get("CPU Name"))
        if "FSB" in name:
            notes["left out: named by clock speed, so a processor cannot be matched to it"].append(name)
            continue
        if re.search(r"\bAF\)?$", name):
            notes["left out: reports the same name as the first-generation part"].append(name)
            continue
        codename = clean(get("Codename"))
        memory_type, memory_mts = memory(get)
        cores, p, e = whole(get("Total Cores")), whole(get("P-cores")), whole(get("E-cores"))
        unlocked = clean(get("Unlocked / Overclockable")).lower()
        igpu = clean(get("Integrated Graphics"))
        l3 = number(get("L3 / Last-Level Cache (MB)"))
        row = {
            "vendor": vendor,
            "family": clean(get("Brand / Line")) or clean(get("Product Family")),
            "codename": re.sub(r"\s+AM5$", "", codename),
            "microarchitecture": architecture(vendor, codename),
            "launch": launch(get("Launch Date"), get("Launch Year")),
            "socket": clean(get("Socket")),
            "cores": cores,
            "threads": whole(get("Total Threads")),
            "p_cores": p if e else "",
            "e_cores": e if e else "",
            "ccds": "",
            "base_ghz": number(get("Base Clock (GHz)")),
            "boost_ghz": number(get("Max Boost Clock (GHz)")),
            "l2_mb": number(get("L2 Cache (MB)")),
            "l3_mb": "" if codename.lower() in NO_L3 else l3,
            "rated_power_w": whole(get("TDP / Base Power (W)")),
            "turbo_power_w": whole(get("Max Turbo Power (W)")),
            "max_temp_c": junction_limit(get),
            "memory_type": memory_type,
            "memory_mts": memory_mts,
            "memory_channels": whole(get("Memory Channels")),
            "pcie_gen": pcie_generation(get("PCIe Version")),
            "pcie_lanes": whole(get("PCIe Lanes")),
            "igpu": "" if igpu.lower() in ("none", "n/a") else igpu,
            "unlocked": {"yes": 1, "no": 0}.get(unlocked, ""),
            "source": source_of(clean(get("Data Source"))),
        }
        for model in models_of(get("CPU Name")):
            rows.append(dict(row, model=model, x3d=1 if "X3D" in model else 0))
    return rows


def validate(rows, notes):
    unique = {}
    for row in rows:
        name = row["model"]
        if not name or not row["family"] or row["cores"] == "":
            notes["dropped: no model name, family or core count"].append(name or "(no name)")
            continue
        for key, (low, high) in RANGES.items():
            if row[key] != "" and not low <= row[key] <= high:
                notes["blanked %s: out of range" % key].append("%s (%s)" % (name, row[key]))
                row[key] = ""
        if row["threads"] != "" and not row["cores"] <= row["threads"] <= 4 * row["cores"]:
            notes["blanked threads: does not fit the core count"].append(name)
            row["threads"] = ""
        if row["base_ghz"] != "" and row["boost_ghz"] != "" and row["boost_ghz"] < row["base_ghz"]:
            notes["blanked boost_ghz: below the base clock"].append(name)
            row["boost_ghz"] = ""
        kept = unique.setdefault(name.lower(), row)
        if kept is not row and any(kept[k] != row[k] for k in COLUMNS if k not in ("launch", "source", "model")):
            notes["listed twice with different figures, kept the first"].append(name)
    return list(unique.values())


def text_of(value):
    if isinstance(value, float):
        return ("%.4f" % value).rstrip("0").rstrip(".")
    return str(value)


def natural(text):
    return [(0, int(p), "") if p.isdigit() else (1, 0, p) for p in re.split(r"(\d+)", text.lower()) if p]


def write_csv(path, rows, date):
    rows.sort(key=lambda r: (r["vendor"], natural(r["family"]), natural(r["model"])))
    out = io.StringIO()
    out.write("# x86 processors: desktop, workstation, server, embedded, and AMD's soldered laptop chips\n")
    out.write("# Sources, per row in the last column: Intel ARK and AMD product specification pages (November 2026),\n")
    out.write("# Wikipedia's processor lists (CC BY-SA 4.0, https://creativecommons.org/licenses/by-sa/4.0/), BuildCores OpenDB\n")
    out.write("# Changes: columns selected and normalised from a compiled workbook\n")
    out.write("# generated: %s\n" % date)
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(COLUMNS)
    for row in rows:
        writer.writerow([text_of(row[c]) for c in COLUMNS])
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(out.getvalue())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--workbook", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--date", required=True)
    args = parser.parse_args()
    notes = collections.defaultdict(list)
    rows = validate(read_rows(args.workbook, notes), notes)
    if not rows:
        raise SystemExit("No rows read. Nothing was written.")
    write_csv(args.out, rows, args.date)
    print("%d rows written" % len(rows))
    for reason, names in sorted(notes.items()):
        shown = ", ".join(names[:5]) + (", ..." if len(names) > 5 else "")
        print("  %d %s: %s" % (len(names), reason, shown.encode("ascii", "replace").decode()))


if __name__ == "__main__":
    main()
