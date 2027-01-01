"""Builds data/processors.csv from Wikipedia's processor lists (development-time tool).

Run through update.ps1. Standard library only; run with `python -I`.
Downloaded pages are untrusted data: they are parsed, never executed or followed.

Nothing is filled in from memory. A value comes either from a table row, or from PLATFORM_* below, which
holds statements a source page makes about all parts of one section (each entry names its page).
"""

import argparse
import csv
import io
import json
import os
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from html.parser import HTMLParser

API = "https://en.wikipedia.org/w/api.php"
USER_AGENT = "hardware-table-builder/1.0 (offline development tool)"
DELAY_SECONDS = 6
CACHE_HOURS = 24

COLUMNS = ("vendor,model,family,codename,microarchitecture,launch,socket,cores,threads,p_cores,e_cores,ccds,"
           "base_ghz,boost_ghz,l2_mb,l3_mb,x3d,rated_power_w,turbo_power_w,max_temp_c,memory_type,memory_mts,"
           "memory_channels,pcie_gen,pcie_lanes,igpu,unlocked,source_page,source_revision").split(",")

PAGE_RYZEN = "List of AMD Ryzen processors"
PAGE_CORE = "List of Intel Core desktop processors"
PAGE_XEON_SKL = "List of Intel Xeon processors (Skylake-based)"
PAGE_XEON_CLX = "List of Intel Xeon processors (Cascade Lake-based)"
PAGE_XEON_ICL = "List of Intel Xeon processors (Ice Lake-based)"
PAGE_XEON_CFL = "List of Intel Xeon processors (Coffee Lake-based)"
PAGE_XEON_RKL = "List of Intel Xeon processors (Rocket Lake-based)"
PAGE_SPR = "Sapphire Rapids"
PAGE_GNR = "Granite Rapids"
PAGE_RPL = "Raptor Lake"

MICROARCHITECTURES = {
    "AMD": {"Zen", "Zen+", "Zen 2", "Zen 3", "Zen 3+", "Zen 4", "Zen 5"},
    "Intel": {"Skylake", "Kaby Lake", "Coffee Lake", "Comet Lake", "Rocket Lake", "Alder Lake", "Raptor Lake",
              "Arrow Lake", "Skylake-X", "Cascade Lake", "Ice Lake", "Sapphire Rapids", "Emerald Rapids",
              "Granite Rapids"},
}


# ---------------------------------------------------------------------------------------------------------------
# Section-wide statements taken from page prose.
# ---------------------------------------------------------------------------------------------------------------

def platform(socket, mem_type, mts, channels, gen, lanes, **extra):
    values = {"socket": socket, "memory_type": mem_type, "memory_mts": mts, "memory_channels": channels,
              "pcie_gen": gen, "pcie_lanes": lanes}
    values.update(extra)
    return values


# AMD. Page: "List of AMD Ryzen processors", the "Common features of ..." list of each desktop section.
# Key: (section code name, is the "with Radeon Graphics" section). l2_core = L2 MB per core.
PLATFORM_AMD = {
    ("Summit Ridge", False): platform("AM4", "DDR4", 2666, 2, 3, 24, l2_core=0.5),
    ("Whitehaven", False): platform("TR4", "DDR4", 2666, 4, 3, 64, l2_core=0.5),
    ("Raven Ridge", True): platform("AM4", "DDR4", 2933, 2, 3, 16, l2_core=0.5),
    ("Pinnacle Ridge", False): platform("AM4", "DDR4", 2933, 2, 3, 24, l2_core=0.5),
    ("Colfax", False): platform("TR4", "DDR4", 2933, 4, 3, 64, l2_core=0.5),
    ("Picasso", True): platform("AM4", "DDR4", 2933, 2, 3, 20, l2_core=0.5),
    ("Matisse", False): platform("AM4", "DDR4", 3200, 2, 4, 24, l2_core=0.5),
    # Threadripper and Threadripper PRO differ; see AMD_PRO_PLATFORM.
    ("Castle Peak", False): platform("sTRX4", "DDR4", 3200, 4, 4, 64, l2_core=0.5),
    ("Renoir", False): platform("AM4", "DDR4", 3200, 2, 3, 24, l2_core=0.5),
    ("Renoir", True): platform("AM4", "DDR4", 3200, 2, 3, 24, l2_core=0.5),
    ("Vermeer", False): platform("AM4", "DDR4", 3200, 2, 4, 24, l2_core=0.5),
    ("Cezanne", False): platform("AM4", "DDR4", 3200, 2, 3, 24, l2_core=0.5),
    ("Cezanne", True): platform("AM4", "DDR4", 3200, 2, 3, 24, l2_core=0.5),
    ("Chagall", False): platform("sWRX8", "DDR4", 3200, 8, 4, 128, l2_core=0.5),
    ("Raphael", False): platform("AM5", "DDR5", 5200, 2, 5, 28, l2_core=1.0, igpu="Radeon Graphics"),
    # 48 Gen 5 + 24 Gen 4 usable + 4 Gen 4 to the chipset.
    ("Storm Peak", False): platform("sTR5", "DDR5", 5200, 4, 5, 76, l2_core=1.0),
    ("Phoenix", False): platform("AM5", "DDR5", 5200, 2, 4, 20, l2_core=1.0),
    # 14 lanes instead of 20 on models with Zen 4c cores (applied per row).
    ("Phoenix", True): platform("AM5", "DDR5", 5200, 2, 4, 20, l2_core=1.0),
    ("Granite Ridge", False): platform("AM5", "DDR5", 5600, 2, 5, 28, l2_core=1.0, igpu="Radeon Graphics"),
    ("Shimada Peak", False): platform("sTR5", "DDR5", 6400, 4, 5, 80, l2_core=1.0),
}

# The Threadripper PRO halves of the mixed sections (same page, same lists).
AMD_PRO_PLATFORM = {
    "Castle Peak": {"socket": "sWRX8", "memory_channels": 8, "pcie_lanes": 128},
    "Storm Peak": {"memory_channels": 8, "pcie_lanes": 132},  # 128 Gen 5 + 4 to the chipset
    "Shimada Peak": {"memory_channels": 8, "pcie_lanes": 128},
}

# Same page, Pinnacle Ridge list: these two support DDR4-2666 only.
AMD_MEMORY_EXCEPTIONS = {"Ryzen 7 2700E": 2666, "Ryzen 5 2600E": 2666}

# Same page, footnotes "Model also available as PRO version ...". PRO model -> (row it is a version of,
# release date the footnote states). The PRO row takes that row's figures and is locked. The 43x5/53x5
# "refresh models" the footnotes also name are left out: nothing states their figures.
PRO_FROM_FOOTNOTE = {
    "Ryzen 5 PRO 2400G": ("Ryzen 5 2400G", "May 2018"),
    "Ryzen 5 PRO 2400GE": ("Ryzen 5 2400GE", "May 2018"),
    "Ryzen 3 PRO 2200G": ("Ryzen 3 2200G", "May 2018"),
    "Ryzen 3 PRO 2200GE": ("Ryzen 3 2200GE", "May 2018"),
    "Ryzen 7 PRO 2700X": ("Ryzen 7 2700X", "September 2018"),
    "Ryzen 7 PRO 2700": ("Ryzen 7 2700", "September 2018"),
    "Ryzen 5 PRO 2600": ("Ryzen 5 2600", "September 2018"),
    "Ryzen 9 PRO 3900": ("Ryzen 9 3900", "September 2019"),
    "Ryzen 7 PRO 3700": ("Ryzen 7 3700X", "September 2019"),
    "Ryzen 5 PRO 3600": ("Ryzen 5 3600", "September 2019"),
    "Ryzen 7 PRO 4750G": ("Ryzen 7 4700G", "July 2020"),
    "Ryzen 7 PRO 4750GE": ("Ryzen 7 4700GE", "July 2020"),
    "Ryzen 5 PRO 4650G": ("Ryzen 5 4600G", "July 2020"),
    "Ryzen 5 PRO 4650GE": ("Ryzen 5 4600GE", "July 2020"),
    "Ryzen 3 PRO 4350G": ("Ryzen 3 4300G", "July 2020"),
    "Ryzen 3 PRO 4350GE": ("Ryzen 3 4300GE", "July 2020"),
    "Ryzen 7 PRO 5750G": ("Ryzen 7 5700G", "June 2021"),
    "Ryzen 7 PRO 5750GE": ("Ryzen 7 5700GE", "June 2021"),
    "Ryzen 5 PRO 5650G": ("Ryzen 5 5600G", "June 2021"),
    "Ryzen 5 PRO 5650GE": ("Ryzen 5 5600GE", "June 2021"),
    "Ryzen 3 PRO 5350G": ("Ryzen 3 5300G", "June 2021"),
    "Ryzen 3 PRO 5350GE": ("Ryzen 3 5300GE", "June 2021"),
    "Ryzen 5 PRO 7445": ("Ryzen 5 7400", ""),
    "Ryzen 7 PRO 8700G": ("Ryzen 7 8700G", ""),
    "Ryzen 5 PRO 8600G": ("Ryzen 5 8600G", ""),
    "Ryzen 5 PRO 8500G": ("Ryzen 5 8500G", ""),
    "Ryzen 5 PRO 8500GE": ("Ryzen 5 8500GE", ""),
    "Ryzen 3 PRO 8300G": ("Ryzen 3 8300G", ""),
    "Ryzen 3 PRO 8300GE": ("Ryzen 3 8300GE", ""),
    "Ryzen 7 PRO 9755X3D": ("Ryzen 7 9800X3D", ""),
    "Ryzen 5 PRO 9645": ("Ryzen 5 9600X", ""),
}

# Intel desktop. Page: "List of Intel Core desktop processors", the "Common features of ..." list of each
# section. arch = microarchitecture of the section; l2_core = L2 MB per core (hybrid sections: see l2_hybrid).
PLATFORM_CORE = {
    "Skylake-S": platform("LGA 1151", "DDR4/DDR3L", 2133, 2, 3, 16, arch="Skylake", l2_core=0.25),
    "Skylake-H": platform("BGA 1440", "DDR4/DDR3L", 2133, 2, 3, 16, arch="Skylake", l2_core=0.25),
    "Kaby Lake-S": platform("LGA 1151", "DDR4/DDR3L", 2400, 2, 3, 16, arch="Kaby Lake", l2_core=0.25),
    # Memory speed and lanes differ by model (applied per row).
    "Skylake-X": platform("LGA 2066", "DDR4", 2400, 4, 3, 44, arch="Skylake-X", l2_core=1.0, unlocked=("X", "XE")),
    "Kaby Lake-X": platform("LGA 2066", "DDR4", 2666, 2, 3, 16, arch="Kaby Lake", l2_core=0.25, unlocked=("X",)),
    # i3 2400, i5 and up 2666 (applied per row). Xeon E memory comes from the Xeon list page.
    "Coffee Lake-S": platform("LGA 1151-2", "DDR4", 2400, 2, 3, 16, arch="Coffee Lake", l2_core=0.25),
    # i3 2400, i5 and up 2667 (applied per row).
    "Coffee Lake-R": platform("LGA 1151-2", "DDR4", 2400, 2, 3, 16, arch="Coffee Lake", l2_core=0.25),
    "Skylake-X (9xxx)": platform("LGA 2066", "DDR4", 2666, 4, 3, 44, arch="Skylake-X", l2_core=1.0,
                                 unlocked=("X", "XE")),
    # i3/i5 2666, i7 and up 2933 (applied per row).
    "Comet Lake-S": platform("LGA 1200", "DDR4", 2666, 2, 3, 16, arch="Comet Lake", l2_core=0.25),
    "Comet Lake-S (refresh)": platform("LGA 1200", "DDR4", 2666, 2, 3, 16, arch="Comet Lake", l2_core=0.25),
    "Cascade Lake-X (10xxx)": platform("LGA 2066", "DDR4", 2933, 4, 3, 48, arch="Cascade Lake", l2_core=1.0,
                                       unlocked=("X", "XE")),
    "Rocket Lake-S": platform("LGA 1200", "DDR4", 3200, 2, 4, 20, arch="Rocket Lake", l2_core=0.5),
    # 16 lanes of PCIe 5.0 and 4 of PCIe 4.0.
    "Alder Lake-S": platform("LGA 1700", "DDR4/DDR5", 4800, 2, 5, 20, arch="Alder Lake"),
    "Raptor Lake-S": platform("LGA 1700", "DDR4/DDR5", 5600, 2, 5, 20, arch="Raptor Lake"),
    "Raptor Lake-S Refresh": platform("LGA 1700", "DDR4/DDR5", 5600, 2, 5, 20, arch="Raptor Lake"),
    # 20 lanes of PCIe 5.0 and 4 of PCIe 4.0. DDR5-6400 with CUDIMM; "Plus" models 7200.
    "Arrow Lake-S": platform("LGA 1851", "DDR5", 6400, 2, 5, 24, arch="Arrow Lake"),
}

# Core desktop page sections of 6th generation and later that are deliberately left out.
SKIPPED_CORE_SECTIONS = {
    "Broadwell-E": "Broadwell is outside the microarchitecture list",
    "Tiger Lake-B": "Tiger Lake is outside the microarchitecture list",
}

# Xeon E memory: "List of Intel Xeon processors (Coffee Lake-based)" states DDR4-2666 ECC for all of E-2100/2200;
# "(Rocket Lake-based)" states DDR4-3200 ECC for W-1300 and E-2300.
XEON_E_COFFEE_MTS = 2666

# Xeon workstation list pages: "PCI Express lanes: N" under each part's heading. The PCIe generation is stated
# only for W-2200 (Core desktop page, Cascade Lake-X list). W-3175X: "unlocked clock multiplier".
PLATFORM_XEON_LISTS = {
    "Xeon W-21xx (uniprocessor)": {"codename": "Skylake-W", "arch": "Skylake-X", "pcie_lanes": 48},
    "Xeon W-31xx (uniprocessor)": {"codename": "Skylake-W", "arch": "Skylake-X", "pcie_lanes": 48, "unlocked": 1},
    "Xeon W-22xx (uniprocessor)": {"codename": "Cascade Lake-W", "arch": "Cascade Lake", "pcie_lanes": 48,
                                   "pcie_gen": 3},
    "Xeon W-32xx (uniprocessor)": {"codename": "Cascade Lake-W", "arch": "Cascade Lake", "pcie_lanes": 64},
    "Xeon W-3300 (uniprocessor)": {"codename": "Ice Lake-W", "arch": "Ice Lake", "pcie_lanes": 64},
}

# "Sapphire Rapids": infobox socket; workstation section text for lanes (PCIe 5.0), release and the X suffix.
PLATFORM_SPR = {
    "Xeon W-2400": {"pcie_lanes": 64, "launch": "February 2023"},
    "Xeon W-3400": {"pcie_lanes": 112, "launch": "February 2023"},
    "Xeon W-2500": {"pcie_lanes": 64},
    "Xeon W-3500": {"pcie_lanes": 112},
}

# "Granite Rapids": Granite Rapids-WS announced February 2, 2026 on LGA 4710.
PLATFORM_GNR = {"socket": "LGA 4710", "launch": "February 2026"}

# Xeon E-2400 socket: "List of Intel Core desktop processors", 14th generation / Xeon E-2400 heading.
XEON_E2400_SOCKET = "LGA 1700"


# ---------------------------------------------------------------------------------------------------------------
# Fetching
# ---------------------------------------------------------------------------------------------------------------

class Fetcher:
    def __init__(self, cache_dir, refresh):
        self.cache_dir = cache_dir
        self.refresh = refresh
        self.last_request = 0.0

    def page(self, title):
        path = os.path.join(self.cache_dir, re.sub(r"[^A-Za-z0-9]+", "_", title) + ".json")
        if not self.refresh and os.path.exists(path) and time.time() - os.path.getmtime(path) < CACHE_HOURS * 3600:
            with open(path, encoding="utf-8") as f:
                return json.load(f)
        query = urllib.parse.urlencode({"action": "parse", "page": title, "prop": "text|revid", "format": "json",
                                        "formatversion": "2", "redirects": "1"})
        request = urllib.request.Request(API + "?" + query, headers={"User-Agent": USER_AGENT})
        for _ in range(6):
            time.sleep(max(0.0, self.last_request + DELAY_SECONDS - time.time()))
            self.last_request = time.time()
            try:
                print("fetching: " + title, flush=True)
                with urllib.request.urlopen(request, timeout=120) as response:
                    data = json.load(response)
                break
            except urllib.error.HTTPError as error:
                if error.code not in (429, 503):
                    raise
                retry = error.headers.get("Retry-After", "")
                wait = min(int(retry) if retry.isdigit() else 30, 300) + 2
                print("rate limited, waiting %d s" % wait, flush=True)
                time.sleep(wait)
        else:
            raise SystemExit("Wikipedia keeps rate limiting; try again later.")
        if "parse" not in data:
            raise SystemExit("No page '%s': %s" % (title, data.get("error", {}).get("info", "unknown error")))
        with open(path, "w", encoding="utf-8") as f:
            json.dump(data, f)
        return data


# ---------------------------------------------------------------------------------------------------------------
# HTML tables
# ---------------------------------------------------------------------------------------------------------------

VOID_TAGS = {"br", "img", "input", "meta", "link", "hr", "wbr", "source", "area", "col"}


class TableParser(HTMLParser):
    """Collects tables with the headings above them. Footnote marks and hidden text are dropped."""

    def __init__(self):
        super().__init__()
        self.headings = {}
        self.level = None
        self.heading_text = ""
        self.stack = []
        self.tables = []
        self.skip = 0

    def handle_starttag(self, tag, attrs):
        if self.skip:
            if tag not in VOID_TAGS:
                self.skip += 1
            return
        a = dict(attrs)
        cls = a.get("class") or ""
        hidden = "display:none" in (a.get("style") or "").replace(" ", "")
        if (tag in ("style", "script") or (tag == "sup" and ("reference" in cls or "Inline-Template" in cls))
                or (tag == "span" and "mw-editsection" in cls) or hidden):
            if tag not in VOID_TAGS:
                self.skip = 1
            return
        if tag in ("h2", "h3", "h4", "h5"):
            self.level = int(tag[1])
            self.heading_text = ""
        elif tag == "table":
            self.stack.append({"rows": [], "cell": None, "row": None, "class": cls,
                               "heads": [v for _, v in sorted(self.headings.items())]})
        elif self.stack:
            table = self.stack[-1]
            if tag == "tr":
                table["row"] = []
            elif tag in ("td", "th"):
                table["cell"] = {"t": "", "r": span(a.get("rowspan")), "c": span(a.get("colspan"))}
            elif tag == "br" and table["cell"] is not None:
                table["cell"]["t"] += " "

    def handle_endtag(self, tag):
        if self.skip:
            if tag not in VOID_TAGS:
                self.skip -= 1
            return
        if tag in ("h2", "h3", "h4", "h5") and self.level:
            self.headings = {k: v for k, v in self.headings.items() if k < self.level}
            self.headings[self.level] = clean(self.heading_text)
            self.level = None
        elif self.stack:
            table = self.stack[-1]
            if tag in ("td", "th") and table["cell"] is not None:
                table["cell"]["t"] = clean(table["cell"]["t"])
                if table["row"] is None:
                    table["row"] = []
                table["row"].append(table["cell"])
                table["cell"] = None
            elif tag == "tr" and table["row"] is not None:
                table["rows"].append(table["row"])
                table["row"] = None
            elif tag == "table":
                self.tables.append(self.stack.pop())

    def handle_data(self, data):
        if self.skip:
            return
        if self.level:
            self.heading_text += data
        elif self.stack and self.stack[-1]["cell"] is not None:
            self.stack[-1]["cell"]["t"] += data


def span(value):
    digits = re.sub(r"\D", "", value or "")
    return min(int(digits), 200) if digits else 1


def clean(text):
    text = re.sub(r"\[[^\]]{0,40}\]", "", text)
    text = re.sub("[\u200b-\u200f\u00ad\ufeff\u00ae\u2122]", "", text)
    return " ".join(text.split())


def grid(table):
    """Expands rowspan and colspan into a rectangular list of cell texts per row."""
    result = []
    pending = {}
    for row in table["rows"]:
        out = []
        column = 0
        index = 0
        while index < len(row) or any(k >= column for k in pending):
            if column in pending:
                text, left = pending[column]
                out.append(text)
                if left <= 1:
                    del pending[column]
                else:
                    pending[column] = (text, left - 1)
                column += 1
                continue
            if index >= len(row):
                out.append("")
                column += 1
                continue
            cell = row[index]
            index += 1
            for _ in range(cell["c"]):
                out.append(cell["t"])
                if cell["r"] > 1:
                    pending[column] = (cell["t"], cell["r"] - 1)
                column += 1
        result.append(out)
    return result


HEADER_STARTS = ("branding and model", "processor branding", "model", "model number")


class Table:
    def __init__(self, raw):
        self.heads = raw["heads"]
        self.section = raw["heads"][-1] if raw["heads"] else ""
        rows = grid(raw)
        header_count = 0
        while header_count < len(rows) and rows[header_count] and rows[header_count][0].lower() in HEADER_STARTS:
            header_count += 1
        width = max((len(r) for r in rows), default=0)
        self.labels = []
        for column in range(width):
            parts = []
            for row in rows[:header_count]:
                if column < len(row) and row[column].lower() not in parts:
                    parts.append(row[column].lower())
            self.labels.append("|".join(parts))
        self.has_header = header_count > 0
        self.rows = [r + [""] * (width - len(r)) for r in rows[header_count:]]

    def column(self, *must, without=()):
        """First column whose header contains every word in `must` and none in `without`."""
        found = self.columns(*must, without=without)
        return found[0] if found else None

    def columns(self, *must, without=()):
        return [i for i, label in enumerate(self.labels)
                if all(m in label for m in must) and not any(w in label for w in without)]

    def cell(self, row, *must, without=()):
        index = self.column(*must, without=without)
        return "" if index is None else row[index]


def tables_of(data):
    parser = TableParser()
    parser.feed(data["parse"]["text"])
    return [Table(t) for t in parser.tables if "wikitable" in t["class"]]


# ---------------------------------------------------------------------------------------------------------------
# Cell values
# ---------------------------------------------------------------------------------------------------------------

MONTHS = ["jan", "feb", "mar", "apr", "may", "jun", "jul", "aug", "sep", "oct", "nov", "dec"]


def empty(text):
    return text.strip() in ("", "?", "TBA", "TBD") or bool(re.match(r"^(\W*N/a|N/A|\u2014|\u2013|-)", text.strip()))


def number(text, unit=""):
    """The leading number of a cell ("4.0 (3.7)" -> 4.0, "4.1 / 3.2" -> 4.1). Ranges give None."""
    if empty(text):
        return None
    t = re.sub(r"\([^)]*\)", " ", text).strip()
    m = re.match(r"^(\d+(?:\.\d+)?)\s*(?:%s)?(?=\s*$|\s*/|\s+[A-Za-z(])" % (unit or "GHz|W|MB"), t)
    return float(m.group(1)) if m else None


def highest_clock(texts):
    """The highest GHz figure among turbo cells such as "3.7/3.9", "?/4.0 GHz" or "5.8"."""
    values = []
    for text in texts:
        if empty(text) and not text.strip().startswith("?/") and not text.strip().startswith("-/"):
            continue
        for part in re.sub(r"GHz|\([^)]*\)", " ", text).split("/"):
            m = re.match(r"^\s*(\d+\.\d+|\d)\s*$", part)
            if m:
                values.append(float(m.group(1)))
    return max(values) if values else None


def cores_threads(text):
    m = re.match(r"^\s*(\d+)\s*\((\d+)\)", text)
    return (int(m.group(1)), int(m.group(2))) if m else (None, None)


def quarter(text):
    """"August 10, 2017" -> "Q3 2017"; "Q4'23" -> "Q4 2023"; a bare year stays a year."""
    m = re.search(r"Q([1-4])\s*['\u2019]?\s*(\d{4}|\d{2})\b", text)
    if m:
        year = m.group(2) if len(m.group(2)) == 4 else "20" + m.group(2)
        return "Q%s %s" % (m.group(1), year)
    m = re.search(r"\b(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)[a-z]*\.?\s*(?:\d{1,2}\s*,?\s*)?(20\d\d)", text)
    if m:
        return "Q%d %s" % (MONTHS.index(m.group(1).lower()) // 3 + 1, m.group(2))
    m = re.match(r"^\s*(20\d\d)\b", text)
    return m.group(1) if m else ""


def igpu_name(text):
    return "" if empty(text) else text


def new_row(vendor, model, family, page, revision):
    row = {c: "" for c in COLUMNS}
    row.update(vendor=vendor, model=model, family=family, x3d=0, unlocked=0, source_page=page,
               source_revision=revision)
    return row


def put(row, values, *keys):
    for key in keys or values:
        if key in values and values[key] is not None:
            row[key] = values[key]


PLATFORM_KEYS = ("socket", "memory_type", "memory_mts", "memory_channels", "pcie_gen", "pcie_lanes")


class Notes:
    def __init__(self):
        self.lines = []

    def add(self, line):
        if line not in self.lines:
            self.lines.append(line)


# ---------------------------------------------------------------------------------------------------------------
# AMD
# ---------------------------------------------------------------------------------------------------------------

def read_amd(data, notes):
    page = data["parse"]["title"]
    revision = data["parse"]["revid"]
    rows = []
    for table in tables_of(data):
        if "Desktop processors" not in table.heads or not table.has_header:
            continue
        section = table.section
        codename = section.split(" (")[0].strip()
        graphics = "with Radeon Graphics" in section
        zen = re.search(r"Zen ?(\d\+?|\+)?", section)
        arch = ""
        if zen:
            tail = zen.group(1) or ""
            arch = "Zen" + ("+" if tail == "+" else " " + tail if tail else "")
        section_platform = PLATFORM_AMD.get((codename, graphics))
        if section_platform is None:
            if not codename.startswith("Gorgon"):
                notes.add("AMD desktop section without a PLATFORM_AMD entry, rows skipped: " + section)
            else:
                notes.add("Left out (Ryzen AI series is outside Ryzen 1000-9000): " + section)
            continue
        for cells in table.rows:
            brand, suffix = cells[0], cells[1]
            if not brand.startswith("Ryzen"):
                if brand and brand != suffix:
                    notes.add("Left out (not sold as Ryzen): %s %s" % (brand, suffix))
                continue
            suffix = suffix.replace(" Dual Edition", "")
            if "(AF)" in suffix:
                notes.add("Left out (same brand string as the first-generation part): %s %s" % (brand, suffix))
                continue
            # The page writes "1700X PRO"; the brand string reads "Ryzen 7 PRO 1700X".
            suffix = re.sub(r"^(\S+) PRO$", r"PRO \1", suffix)
            model = clean(brand + " " + suffix)
            cores, threads = cores_threads(table.cell(cells, "cores (threads)"))
            if cores is None:
                continue
            threadripper_pro = "Threadripper PRO" in model
            family = "Threadripper PRO" if threadripper_pro else "Threadripper" if "Threadripper" in model else "Ryzen"
            row = new_row("AMD", model, family, page, revision)
            row["codename"] = codename
            row["microarchitecture"] = arch
            row["cores"], row["threads"] = cores, threads
            put(row, section_platform, *PLATFORM_KEYS)
            if threadripper_pro:
                put(row, AMD_PRO_PLATFORM.get(codename, {}))
            if model in AMD_MEMORY_EXCEPTIONS:
                row["memory_mts"] = AMD_MEMORY_EXCEPTIONS[model]
            zen4c = table.column("zen 4c")
            if zen4c is not None and not empty(cells[zen4c]):
                row["pcie_lanes"] = 14
            row["base_ghz"] = number(table.cell(cells, "base", without=("gpu",)))
            boost = table.columns("boost", without=("base", "gpu", "xfr")) or table.columns("pb2") \
                or table.columns("pbo")
            row["boost_ghz"] = number(cells[boost[0]]) if boost else None
            row["l3_mb"] = number(table.cell(cells, "l3"))
            row["l2_mb"] = cores * section_platform["l2_core"]
            row["rated_power_w"] = number(table.cell(cells, "tdp"))
            chiplets = re.match(r"^\s*(\d+)\s*\D?\s*CCD", table.cell(cells, "chiplets"))
            row["ccds"] = int(chiplets.group(1)) if chiplets else ""
            release = table.column("release date")
            row["launch"] = quarter(cells[release]) if release is not None else ""
            row["x3d"] = 1 if "X3D" in model else 0
            # Page introduction: all consumer desktop Ryzens except PRO models are unlocked.
            row["unlocked"] = 0 if " PRO " in model else 1
            gpu = table.column("gpu", "model")
            if gpu is not None:
                row["igpu"] = igpu_name(cells[gpu])
            elif graphics:
                row["igpu"] = "Radeon Graphics"
            elif "igpu" in section_platform and not model.endswith("F"):
                row["igpu"] = section_platform["igpu"]
            rows.append(row)

    by_model = {r["model"]: r for r in rows}
    for pro, (base, released) in PRO_FROM_FOOTNOTE.items():
        if pro in by_model:
            notes.add("PRO_FROM_FOOTNOTE entry now has its own table row (remove it): " + pro)
        elif base not in by_model:
            notes.add("PRO_FROM_FOOTNOTE: %s not added, no row for %s" % (pro, base))
        else:
            row = dict(by_model[base])
            row.update(model=pro, unlocked=0, launch=quarter(released) if released else "",
                       x3d=1 if "X3D" in pro else 0)
            rows.append(row)
    return rows


# ---------------------------------------------------------------------------------------------------------------
# Intel Core desktop page (Core, Core Ultra, and the Xeon E / W parts listed with them)
# ---------------------------------------------------------------------------------------------------------------

def hybrid_l2(section, model, p_cores, e_cores):
    clusters = -(-e_cores // 4)
    if section == "Alder Lake-S":
        return p_cores * 1.25 + clusters * 2
    if section == "Arrow Lake-S":
        return p_cores * 3 + clusters * 4
    m = re.search(r"-(\d{5})([A-Z]*)", model)
    if not m:
        return None
    value, suffix = int(m.group(1)), m.group(2)
    if section == "Raptor Lake-S":  # "2 MB on i5-13600K/KF and above, 1.25 MB on 13600 and below"
        big = value > 13600 or (value == 13600 and "K" in suffix)
    else:  # "2 MB on i5-14600/T/K/KF and above, 1.25 MB on 14500 and below"
        big = value >= 14600
    return p_cores * (2 if big else 1.25) + clusters * (4 if big else 2)


def per_model_platform(row, section, model):
    """The few statements that depend on the model within a section (same lists as PLATFORM_CORE)."""
    tier = re.match(r"Core i(\d)", model)
    tier = int(tier.group(1)) if tier else 0
    if section == "Skylake-X":
        big = tier == 9 or model == "Core i7-7820X"
        row["memory_mts"] = 2666 if big else 2400
        row["pcie_lanes"] = 44 if tier == 9 else 28
    elif section in ("Coffee Lake-S", "Coffee Lake-R") and tier >= 5:
        row["memory_mts"] = 2666 if section == "Coffee Lake-S" else 2667
    elif section == "Comet Lake-S" and tier >= 7:
        row["memory_mts"] = 2933
    elif section == "Arrow Lake-S" and model.endswith("Plus"):
        row["memory_mts"] = 7200


def read_core(data, notes):
    page = data["parse"]["title"]
    revision = data["parse"]["revid"]
    rows = []
    seen_sections = set()
    for table in tables_of(data):
        if not table.has_header:
            continue
        section = table.section
        if section in SKIPPED_CORE_SECTIONS:
            notes.add("Left out: %s (%s)" % (section, SKIPPED_CORE_SECTIONS[section]))
            continue
        section_platform = PLATFORM_CORE.get(section)
        if section_platform is None:
            generation = table.heads[-2] if len(table.heads) > 1 else ""
            m = re.search(r"\((\d+)(?:st|nd|rd|th) gen", generation)
            if "Ultra" in generation or (m and int(m.group(1)) >= 6):
                notes.add("Intel desktop section without a PLATFORM_CORE entry, rows skipped: " + section)
            continue
        seen_sections.add(section)
        hybrid = table.column("p-core", "cores (threads)") is not None
        for cells in table.rows:
            brand = cells[0]
            if not (brand.startswith("Core i") or brand.startswith("Core Ultra") or brand in ("Xeon E", "Xeon W")):
                continue
            suffix = cells[1]
            if brand.startswith("Core i"):
                model, family = "%s-%s" % (brand, suffix), "Core"
            elif brand.startswith("Core Ultra"):
                model, family = "%s %s" % (brand, suffix), "Core Ultra"
            else:
                model, family = "%s-%s" % (brand, suffix), brand
            row = new_row("Intel", model, family, page, revision)
            row["codename"] = section.split(" (")[0]
            row["microarchitecture"] = section_platform["arch"]
            put(row, section_platform, *PLATFORM_KEYS)
            if family == "Xeon W":
                row["memory_mts"] = 3200 if section == "Rocket Lake-S" else ""
            if family == "Xeon E" and section.startswith("Coffee Lake"):
                row["memory_mts"] = XEON_E_COFFEE_MTS
            per_model_platform(row, section, model)

            if hybrid:
                p, pt = cores_threads(table.cell(cells, "p-core", "cores (threads)"))
                e, et = cores_threads(table.cell(cells, "e-core", "cores (threads)"))
                if p is None:
                    continue
                e, et = e or 0, et or 0
                row["cores"], row["threads"] = p + e, pt + et
                if e:
                    row["p_cores"], row["e_cores"] = p, e
                row["l2_mb"] = hybrid_l2(section, model, p, e)
                row["base_ghz"] = number(table.cell(cells, "p-core", "base"))
                turbo = table.columns("p-core", "clock rate", without=("base",))
                row["rated_power_w"] = number(table.cell(cells, "tdp", "base"))
                row["turbo_power_w"] = number(table.cell(cells, "tdp", "turbo"))
            else:
                row["cores"], row["threads"] = cores_threads(table.cell(cells, "cores (threads)"))
                if row["cores"] is None:
                    continue
                row["l2_mb"] = row["cores"] * section_platform["l2_core"] if "l2_core" in section_platform else None
                row["base_ghz"] = number(table.cell(cells, "clock rate", "base", without=("gpu",)))
                turbo = table.columns("clock rate", without=("base", "gpu"))
                row["rated_power_w"] = number(table.cell(cells, "tdp"))
            row["boost_ghz"] = highest_clock([cells[i] for i in turbo])
            row["l3_mb"] = number(table.cell(cells, "smart cache"))
            row["launch"] = quarter(table.cell(cells, "release date"))
            row["igpu"] = igpu_name(table.cell(cells, "gpu", "model"))
            # Section lists: K-suffix (HEDT sections: X and XE) parts have an unlocked multiplier.
            marks = section_platform.get("unlocked", ("K", "KF", "KS"))
            tail = re.search(r"\d([A-Z]*)(?: Plus)?$", suffix)
            row["unlocked"] = 1 if tail and tail.group(1) in marks and not family.startswith("Xeon") else 0
            rows.append(row)
    for section in PLATFORM_CORE:
        if section not in seen_sections:
            notes.add("PLATFORM_CORE section not found on the page: " + section)
    return rows


# ---------------------------------------------------------------------------------------------------------------
# Intel workstation pages
# ---------------------------------------------------------------------------------------------------------------

def read_xeon_list(data, notes):
    """The per-architecture "List of Intel Xeon processors (...)" pages: W-2100, 2200, 3100, 3200, 3300."""
    page = data["parse"]["title"]
    revision = data["parse"]["revid"]
    rows = []
    for table in tables_of(data):
        section_platform = PLATFORM_XEON_LISTS.get(table.section)
        if section_platform is None or not table.has_header:
            continue
        for cells in table.rows:
            model = cells[0]
            if not model.startswith("Xeon W-"):
                continue
            row = new_row("Intel", model, "Xeon W", page, revision)
            row["codename"] = section_platform["codename"]
            row["microarchitecture"] = section_platform["arch"]
            put(row, section_platform, "pcie_lanes", "pcie_gen", "unlocked")
            row["cores"], row["threads"] = cores_threads(table.cell(cells, "cores"))
            row["base_ghz"] = number(table.cell(cells, "frequency"))
            row["boost_ghz"] = highest_clock([table.cell(cells, "turbo")])
            l2 = re.match(r"^\s*(\d+)\s*\D?\s*(\d+(?:\.\d+)?)\s*(KB|MB)", table.cell(cells, "l2"))
            if l2:
                row["l2_mb"] = int(l2.group(1)) * float(l2.group(2)) / (1024 if l2.group(3) == "KB" else 1)
            row["l3_mb"] = number(table.cell(cells, "l3"))
            row["rated_power_w"] = number(table.cell(cells, "tdp"))
            row["socket"] = table.cell(cells, "socket")
            memory = re.search(r"(\d+)\D?\s*(DDR\d)-(\d{4})", table.cell(cells, "memory"))
            if memory:
                row["memory_channels"] = int(memory.group(1))
                row["memory_type"] = memory.group(2)
                row["memory_mts"] = int(memory.group(3))
            row["launch"] = quarter(table.cell(cells, "release date"))
            rows.append(row)
    return rows


def server_memory(row, text):
    """"8-channel 4800 MT/s 4 TB"; with two speeds (RDIMM, MRDIMM) the highest counts."""
    channels = re.search(r"(\d+)-channel", text)
    speeds = [int(s) for s in re.findall(r"(\d{4}) MT/s", text)]
    if channels and speeds:
        row["memory_channels"] = int(channels.group(1))
        row["memory_mts"] = max(speeds)
        row["memory_type"] = "DDR5"


def read_sapphire(data, notes):
    page = data["parse"]["title"]
    revision = data["parse"]["revid"]
    rows = []
    for table in tables_of(data):
        if "Workstation" not in table.section or not table.has_header:
            continue
        series = None
        for cells in table.rows:
            name = cells[0]
            heading = re.match(r"^(Xeon W-\d{4})", name)
            if heading:
                series = heading.group(1)
                continue
            if not re.match(r"^w[3579]-\d{4}", name):
                continue
            if series not in PLATFORM_SPR:
                notes.add("Sapphire Rapids workstation series without a PLATFORM_SPR entry: %s" % series)
                continue
            row = new_row("Intel", "Xeon " + name, "Xeon W", page, revision)
            row["codename"] = "Sapphire Rapids-WS"
            row["microarchitecture"] = "Sapphire Rapids"
            row["socket"] = "LGA 4677"
            row["pcie_gen"] = 5
            row["pcie_lanes"] = PLATFORM_SPR[series]["pcie_lanes"]
            row["launch"] = quarter(PLATFORM_SPR[series].get("launch", ""))
            row["cores"], row["threads"] = cores_threads(table.cell(cells, "cores"))
            row["base_ghz"] = number(table.cell(cells, "clock rate", "base"))
            row["boost_ghz"] = highest_clock([cells[i] for i in table.columns("clock rate", without=("base",))])
            row["l3_mb"] = number(table.cell(cells, "smart cache"))
            server_memory(row, table.cell(cells, "ddr5"))
            row["rated_power_w"] = number(table.cell(cells, "tdp", "base"))
            row["turbo_power_w"] = number(table.cell(cells, "tdp", "turbo"))
            row["unlocked"] = 1 if name.endswith("X") else 0
            rows.append(row)
    return rows


def read_granite(data, notes):
    page = data["parse"]["title"]
    revision = data["parse"]["revid"]
    rows = []
    for table in tables_of(data):
        if table.section != "Granite Rapids-WS" or not table.has_header:
            continue
        for cells in table.rows:
            if not re.match(r"^6\d\d[A-Z]?$", cells[0]):
                continue
            row = new_row("Intel", "Xeon " + cells[0], "Xeon W", page, revision)
            row["codename"] = "Granite Rapids-WS"
            row["microarchitecture"] = "Granite Rapids"
            row["socket"] = PLATFORM_GNR["socket"]
            row["launch"] = quarter(PLATFORM_GNR["launch"])
            row["cores"], row["threads"] = cores_threads(table.cell(cells, "cores"))
            row["base_ghz"] = number(table.cell(cells, "base clock"))
            row["boost_ghz"] = highest_clock([cells[i] for i in table.columns("turbo boost")])
            row["l3_mb"] = number(table.cell(cells, "smart cache"))
            row["rated_power_w"] = number(table.cell(cells, "tdp"))
            server_memory(row, table.cell(cells, "ddr5"))
            row["pcie_gen"] = 5
            row["pcie_lanes"] = number(table.cell(cells, "pci express"))
            rows.append(row)
    return rows


def read_xeon_e2400(data, notes):
    page = data["parse"]["title"]
    revision = data["parse"]["revid"]
    rows = []
    for table in tables_of(data):
        if table.section != "Server processors" or not table.has_header:
            continue
        for cells in table.rows:
            if cells[0] != "Xeon E" or not re.match(r"^24\d\d$", cells[1]):
                continue
            row = new_row("Intel", "Xeon E-" + cells[1], "Xeon E", page, revision)
            row["codename"] = "Raptor Lake-S"
            row["microarchitecture"] = "Raptor Lake"
            row["socket"] = XEON_E2400_SOCKET
            row["cores"], row["threads"] = cores_threads(table.cell(cells, "cores"))
            row["base_ghz"] = number(table.cell(cells, "base"))
            row["boost_ghz"] = highest_clock([table.cell(cells, "turbo")])
            row["l3_mb"] = number(table.cell(cells, "smart cache"))
            row["rated_power_w"] = number(table.cell(cells, "tdp"))
            row["launch"] = quarter(table.cell(cells, "release date"))
            rows.append(row)
    return rows


def listed_xeons(data):
    """Every Xeon E/W model a list page names, to report the ones the table does not cover."""
    listed = set()
    for table in tables_of(data):
        for cells in table.rows:
            if cells and re.match(r"^Xeon [EW]-\d{4}", cells[0]):
                listed.add(cells[0])
    return listed


SOURCES = [
    (PAGE_RYZEN, read_amd),
    (PAGE_CORE, read_core),
    (PAGE_XEON_SKL, read_xeon_list),
    (PAGE_XEON_CLX, read_xeon_list),
    (PAGE_XEON_ICL, read_xeon_list),
    (PAGE_SPR, read_sapphire),
    (PAGE_GNR, read_granite),
    (PAGE_RPL, read_xeon_e2400),
]

# Read only to report Xeon E/W parts that the tables above do not cover.
CROSS_CHECK_PAGES = [PAGE_XEON_CFL, PAGE_XEON_RKL]


# ---------------------------------------------------------------------------------------------------------------
# Validation and output
# ---------------------------------------------------------------------------------------------------------------

RANGES = {
    "base_ghz": (0.5, 7), "boost_ghz": (0.5, 7), "rated_power_w": (5, 500), "turbo_power_w": (5, 500),
    "max_temp_c": (50, 115), "memory_mts": (1000, 12000), "memory_channels": (1, 12), "pcie_gen": (1, 6),
    "pcie_lanes": (1, 200),
}


def validate(rows, notes):
    good = []
    for row in rows:
        for key in COLUMNS:
            if row[key] is None:
                row[key] = ""
        name = row["model"] or "(no model)"
        missing = [k for k in ("vendor", "model", "family", "microarchitecture", "cores", "threads", "source_page",
                               "source_revision") if row[k] == ""]
        if missing:
            notes.add("Dropped %s: no %s" % (name, ", ".join(missing)))
            continue
        if row["microarchitecture"] not in MICROARCHITECTURES[row["vendor"]]:
            notes.add("Dropped %s: microarchitecture %s is not in the list" % (name, row["microarchitecture"]))
            continue
        if not (1 <= row["cores"] <= 256 and row["cores"] <= row["threads"] <= 2 * row["cores"]):
            notes.add("Dropped %s: %s cores, %s threads" % (name, row["cores"], row["threads"]))
            continue
        for key, (low, high) in RANGES.items():
            if row[key] != "" and not low <= row[key] <= high:
                notes.add("Blanked %s of %s: %s is out of range" % (key, name, row[key]))
                row[key] = ""
        if row["base_ghz"] != "" and row["boost_ghz"] != "" and row["boost_ghz"] < row["base_ghz"]:
            notes.add("Blanked boost_ghz of %s: %s is below the base clock" % (name, row["boost_ghz"]))
            row["boost_ghz"] = ""
        good.append(row)

    unique = {}
    for row in good:
        key = row["model"].lower()
        if key not in unique:
            unique[key] = row
            continue
        differs = [k for k in COLUMNS
                   if k not in ("source_page", "source_revision", "launch") and unique[key][k] != row[k]]
        if differs:
            notes.add("Two different rows for %s, kept the first; differs in: %s" % (
                row["model"], ", ".join("%s %s/%s" % (k, unique[key][k], row[k]) for k in differs)))
    return list(unique.values())


def text_of(value):
    if isinstance(value, float):
        return ("%.4f" % value).rstrip("0").rstrip(".")
    return str(value)


def natural(text):
    return [(0, int(p), "") if p.isdigit() else (1, 0, p) for p in re.split(r"(\d+)", text.lower()) if p]


def write_csv(path, rows, date):
    families = ["Core", "Core Ultra", "Xeon W", "Xeon E", "Ryzen", "Threadripper", "Threadripper PRO"]
    rows.sort(key=lambda r: (r["vendor"], families.index(r["family"]), natural(r["model"])))
    out = io.StringIO()
    out.write("# Desktop and workstation x86-64 processors\n")
    out.write("# Source: Wikipedia, licensed CC BY-SA 4.0 (https://creativecommons.org/licenses/by-sa/4.0/)\n")
    out.write("# Changes: extracted and normalised from Wikipedia tables\n")
    out.write("# generated: %s\n" % date)
    writer = csv.writer(out, lineterminator="\n")
    writer.writerow(COLUMNS)
    for row in rows:
        writer.writerow([text_of(row[c]) for c in COLUMNS])
    with open(path, "w", encoding="utf-8", newline="") as f:
        f.write(out.getvalue())


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cache", required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--date", required=True)
    parser.add_argument("--refresh", action="store_true")
    args = parser.parse_args()
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    os.makedirs(args.cache, exist_ok=True)
    fetcher = Fetcher(args.cache, args.refresh)
    notes = Notes()

    rows = []
    for title, reader in SOURCES:
        found = reader(fetcher.page(title), notes)
        if not found:
            raise SystemExit("No rows read from '%s'; the page layout changed. Nothing was written." % title)
        print("%4d rows from %s" % (len(found), title))
        rows.extend(found)

    models = {r["model"] for r in rows}
    for title in CROSS_CHECK_PAGES:
        for model in sorted(listed_xeons(fetcher.page(title)) - models, key=natural):
            notes.add("Listed on '%s' but not in the table (mobile or embedded variants): %s" % (title, model))

    rows = validate(rows, notes)
    write_csv(args.out, rows, args.date)
    print("%d rows written" % len(rows))
    if notes.lines:
        print("\nNotes:")
        for line in notes.lines:
            print("  " + line)


if __name__ == "__main__":
    main()
