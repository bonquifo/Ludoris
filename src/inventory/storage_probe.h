#pragma once
#include "providers.h"

namespace ludoris::inventory {

// Production storage probe: path -> volume -> physical drive extents -> device descriptor / geometry / PCIe link.
class StorageProbe final : public IStorageProbe {
public:
    Result<StorageInfo> describePath(const std::wstring& path) override;
    std::vector<StorageInfo> describeFixedVolumes() override;
};

// Pure helpers, exposed for unit tests.
std::string pcieLinkText(unsigned speedEncoding, unsigned width);                // "PCIe 4.0 x4"; empty for unknown encodings
std::string storageBusTypeName(unsigned storageBusType);                          // STORAGE_BUS_TYPE -> "NVMe", "SATA", ...
std::wstring withLongPathPrefix(const std::wstring& absolutePath);                // "\\?\" prefix for long absolute paths

enum class ExtentLayout { None, SingleDisk, SingleDiskManyExtents, MultipleDisks };
struct ExtentClassification {
    ExtentLayout layout = ExtentLayout::None;
    std::vector<unsigned> disks;   // distinct disk numbers, ascending
    std::string note;              // mapping note (names every disk when more than one)
};
// Pure: classifies the disk numbers of a volume's extents. More than one distinct disk (spanned, striped, RAID,
// Storage Spaces) is ambiguous: no single backing device is claimed.
ExtentClassification classifyDiskExtents(const std::vector<unsigned>& extentDiskNumbers);

}  // namespace ludoris::inventory
