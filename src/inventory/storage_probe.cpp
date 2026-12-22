#include "storage_probe.h"

#include "../platform/win_handle.h"
#include "text_util.h"

#include <windows.h>
#include <winioctl.h>
#include <cfgmgr32.h>
#include <initguid.h>
#include <devpropdef.h>
#include <devpkey.h>
#include <pciprop.h>

#include <algorithm>
#include <cstring>
#include <set>

#pragma comment(lib, "cfgmgr32.lib")

namespace ludoris::inventory {

namespace {

SourceRef source(const char* what) { return SourceRef{what, "", "device"}; }

std::string winErr(const char* api, DWORD code) { return std::string(api) + " failed with Windows error " + std::to_string(code); }

MetricStatus statusFromWin32(DWORD err) {
    switch (err) {
        case ERROR_ACCESS_DENIED:
        case ERROR_PRIVILEGE_NOT_HELD:
            return MetricStatus::Denied;
        case ERROR_INVALID_FUNCTION:
        case ERROR_NOT_SUPPORTED:
        case ERROR_INVALID_PARAMETER:
        case ERROR_NO_SUCH_DEVICE:
            return MetricStatus::Unsupported;
        default:
            return MetricStatus::Invalid;
    }
}

template <class T>
Measured<T> missingFromWin32(const char* api, DWORD err, const char* src) {
    return Measured<T>::missing(statusFromWin32(err), winErr(api, err), source(src));
}

UniqueHandle openNoAccess(const std::wstring& path) {
    return UniqueHandle(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
}

std::string printableString(const char* s, size_t maxLen) {
    std::string out;
    for (size_t i = 0; i < maxLen && s[i] != '\0'; ++i) out.push_back(static_cast<unsigned char>(s[i]) >= 0x20 && static_cast<unsigned char>(s[i]) < 0x7F ? s[i] : '?');
    return trimAscii(out);
}

std::string collapseSpaces(const std::string& s) {
    std::string out;
    bool lastSpace = false;
    for (char c : s) {
        if (c == ' ') {
            if (!lastSpace) out.push_back(c);
            lastSpace = true;
        } else {
            out.push_back(c);
            lastSpace = false;
        }
    }
    return out;
}

// ---- Device descriptor ---------------------------------------------------------------------------------------------

struct DescriptorFacts {
    Measured<std::string> model;
    Measured<std::string> busType;
    unsigned busTypeCode = 0;
    bool busTypeKnown = false;
};

DescriptorFacts queryDescriptor(HANDLE drive) {
    DescriptorFacts f;
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    std::vector<unsigned char> buf(2048);
    DWORD returned = 0;
    if (!DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), buf.data(), static_cast<DWORD>(buf.size()), &returned, nullptr)) {
        const DWORD err = GetLastError();
        f.model = missingFromWin32<std::string>("IOCTL_STORAGE_QUERY_PROPERTY(StorageDeviceProperty)", err, "ioctl.storage_query_property");
        f.busType = f.model;
        return f;
    }
    if (returned < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        f.model = Measured<std::string>::missing(MetricStatus::Invalid, "device descriptor was shorter than its header", source("ioctl.storage_query_property"));
        f.busType = f.model;
        return f;
    }
    const auto* d = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buf.data());
    const size_t valid = std::min<size_t>(returned, d->Size);
    auto readString = [&](DWORD offset) -> std::string {
        if (offset == 0 || offset >= valid) return {};
        return printableString(reinterpret_cast<const char*>(buf.data()) + offset, valid - offset);
    };
    // The serial number offset (d->SerialNumberOffset) is deliberately never read.
    const std::string vendor = readString(d->VendorIdOffset);
    const std::string product = readString(d->ProductIdOffset);
    std::string model = collapseSpaces(trimAscii(vendor + " " + product));
    // NVMe/SCSI-emulated disks report vendor "NVMe"; keep it so the origin of the string is visible.
    if (model.empty()) f.model = Measured<std::string>::missing(MetricStatus::NotCollected, "the device reports no vendor/product string", source("ioctl.storage_query_property"));
    else f.model = Measured<std::string>::ok(model, source("ioctl.storage_query_property"));

    f.busTypeCode = static_cast<unsigned>(d->BusType);
    f.busTypeKnown = true;
    const std::string bus = storageBusTypeName(f.busTypeCode);
    if (bus.empty()) f.busType = Measured<std::string>::missing(MetricStatus::Unsupported, "unrecognized storage bus type code " + std::to_string(f.busTypeCode), source("ioctl.storage_query_property"));
    else f.busType = Measured<std::string>::ok(bus, source("ioctl.storage_query_property"));
    return f;
}

Measured<std::string> queryMediaType(HANDLE drive) {
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR out{};
    DWORD returned = 0;
    if (!DeviceIoControl(drive, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &out, sizeof(out), &returned, nullptr))
        return missingFromWin32<std::string>("IOCTL_STORAGE_QUERY_PROPERTY(StorageDeviceSeekPenaltyProperty)", GetLastError(), "ioctl.storage_seek_penalty");
    if (returned < sizeof(out))
        return Measured<std::string>::missing(MetricStatus::Invalid, "seek-penalty descriptor was too short", source("ioctl.storage_seek_penalty"));
    return Measured<std::string>::ok(out.IncursSeekPenalty ? "HDD" : "SSD", source("ioctl.storage_seek_penalty"));
}

Measured<std::int64_t> queryCapacity(HANDLE drive) {
    std::vector<unsigned char> buf(sizeof(DISK_GEOMETRY_EX) + 256);
    DWORD returned = 0;
    if (!DeviceIoControl(drive, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, nullptr, 0, buf.data(), static_cast<DWORD>(buf.size()), &returned, nullptr))
        return missingFromWin32<std::int64_t>("IOCTL_DISK_GET_DRIVE_GEOMETRY_EX", GetLastError(), "ioctl.disk_geometry_ex");
    if (returned < sizeof(DISK_GEOMETRY_EX))
        return Measured<std::int64_t>::missing(MetricStatus::Invalid, "drive geometry reply was too short", source("ioctl.disk_geometry_ex"));
    const auto* g = reinterpret_cast<const DISK_GEOMETRY_EX*>(buf.data());
    if (g->DiskSize.QuadPart <= 0) return Measured<std::int64_t>::missing(MetricStatus::Invalid, "drive reports a non-positive size", source("ioctl.disk_geometry_ex"));
    return Measured<std::int64_t>::ok(g->DiskSize.QuadPart, source("ioctl.disk_geometry_ex"));
}

// ---- PCIe link via CfgMgr32 ----------------------------------------------------------------------------------------

constexpr GUID kDiskInterfaceGuid = {0x53f56307, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};

struct LinkFacts {
    Measured<std::string> negotiated;
    Measured<std::string> maximum;
};

bool readUint32Property(DEVINST dev, const DEVPROPKEY& key, unsigned& out) {
    DEVPROPTYPE type = 0;
    ULONG size = sizeof(out);
    ULONG value = 0;
    const CONFIGRET cr = CM_Get_DevNode_PropertyW(dev, &key, &type, reinterpret_cast<PBYTE>(&value), &size, 0);
    if (cr != CR_SUCCESS || type != DEVPROP_TYPE_UINT32 || size != sizeof(value)) return false;
    out = value;
    return true;
}

bool locateDiskDevNode(unsigned diskNumber, DEVINST& devInst, std::string& why) {
    ULONG listSize = 0;
    if (CM_Get_Device_Interface_List_SizeW(&listSize, const_cast<GUID*>(&kDiskInterfaceGuid), nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS || listSize < 2) {
        why = "CM_Get_Device_Interface_List_Size found no disk interfaces";
        return false;
    }
    std::wstring list(listSize, L'\0');
    if (CM_Get_Device_Interface_ListW(const_cast<GUID*>(&kDiskInterfaceGuid), nullptr, list.data(), listSize, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) {
        why = "CM_Get_Device_Interface_List failed";
        return false;
    }
    for (const wchar_t* p = list.c_str(); *p; p += wcslen(p) + 1) {
        UniqueHandle h = openNoAccess(p);
        if (!h) continue;
        STORAGE_DEVICE_NUMBER number{};
        DWORD returned = 0;
        if (!DeviceIoControl(h.get(), IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &number, sizeof(number), &returned, nullptr)) continue;
        if (number.DeviceType != FILE_DEVICE_DISK || number.DeviceNumber != diskNumber) continue;

        DEVPROPTYPE type = 0;
        ULONG size = 0;
        CM_Get_Device_Interface_PropertyW(p, &DEVPKEY_Device_InstanceId, &type, nullptr, &size, 0);
        if (size == 0 || type != DEVPROP_TYPE_STRING) continue;
        std::wstring instanceId(size / sizeof(wchar_t), L'\0');
        if (CM_Get_Device_Interface_PropertyW(p, &DEVPKEY_Device_InstanceId, &type, reinterpret_cast<PBYTE>(instanceId.data()), &size, 0) != CR_SUCCESS) continue;
        instanceId.resize(wcslen(instanceId.c_str()));
        if (CM_Locate_DevNodeW(&devInst, instanceId.data(), CM_LOCATE_DEVNODE_NORMAL) == CR_SUCCESS) return true;
    }
    why = "no disk device interface matched PhysicalDrive" + std::to_string(diskNumber);
    return false;
}

std::wstring devNodeInstanceId(DEVINST dev) {
    wchar_t buf[MAX_DEVICE_ID_LEN]{};
    if (CM_Get_Device_IDW(dev, buf, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS) return {};
    return buf;
}

LinkFacts queryNvmeLink(unsigned diskNumber) {
    LinkFacts f;
    auto fail = [&](MetricStatus st, const std::string& why) {
        f.negotiated = Measured<std::string>::missing(st, why, source("cfgmgr32.pci_link"));
        f.maximum = Measured<std::string>::missing(st, why, source("cfgmgr32.pci_link"));
    };
    DEVINST dev = 0;
    std::string why;
    if (!locateDiskDevNode(diskNumber, dev, why)) {
        fail(MetricStatus::NotCollected, "could not find the disk device node: " + why);
        return f;
    }
    // Walk up to the nearest PCI function: for NVMe that is the NVM Express controller.
    DEVINST pci = 0;
    DEVINST cur = dev;
    for (int depth = 0; depth < 8; ++depth) {
        DEVINST parent = 0;
        if (CM_Get_Parent(&parent, cur, 0) != CR_SUCCESS) break;
        const std::wstring id = devNodeInstanceId(parent);
        if (id.rfind(L"PCI\\", 0) == 0) {
            pci = parent;
            break;
        }
        cur = parent;
    }
    if (!pci) {
        fail(MetricStatus::Unsupported, "the disk has no PCI parent device node (not a PCIe-attached device)");
        return f;
    }
    unsigned curSpeed = 0, curWidth = 0, maxSpeed = 0, maxWidth = 0;
    const bool haveCur = readUint32Property(pci, DEVPKEY_PciDevice_CurrentLinkSpeed, curSpeed) && readUint32Property(pci, DEVPKEY_PciDevice_CurrentLinkWidth, curWidth);
    const bool haveMax = readUint32Property(pci, DEVPKEY_PciDevice_MaxLinkSpeed, maxSpeed) && readUint32Property(pci, DEVPKEY_PciDevice_MaxLinkWidth, maxWidth);
    auto build = [&](bool have, unsigned speed, unsigned width, const char* label) -> Measured<std::string> {
        if (!have) return Measured<std::string>::missing(MetricStatus::Unsupported, std::string("the PCI controller does not expose ") + label + " link properties", source("cfgmgr32.pci_link"));
        const std::string text = pcieLinkText(speed, width);
        if (text.empty()) return Measured<std::string>::missing(MetricStatus::Unsupported, std::string(label) + " link speed encoding " + std::to_string(speed) + " is not recognized", source("cfgmgr32.pci_link"));
        return Measured<std::string>::ok(text, source("cfgmgr32.pci_link"));
    };
    f.negotiated = build(haveCur, curSpeed, curWidth, "current");
    f.maximum = build(haveMax, maxSpeed, maxWidth, "maximum");
    return f;
}

// ---- Volume mapping ------------------------------------------------------------------------------------------------

struct VolumeMapping {
    std::string volumeLabel;      // "C:" or the volume GUID path
    std::wstring volumeRoot;      // "C:\" (mount point path)
    std::wstring volumeGuidPath;  // "\\?\Volume{...}\"
    UINT driveType = DRIVE_UNKNOWN;
};

Result<VolumeMapping> mapPathToVolume(const std::wstring& rawPath) {
    if (rawPath.empty()) return makeError(ErrorCode::InvalidArgument, Subsystem::Inventory, "No path was given.", "empty path");
    std::wstring path = withLongPathPrefix(rawPath);
    std::wstring full(path.size() + 4, L'\0');
    DWORD n = GetFullPathNameW(path.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    if (n >= full.size()) {
        full.assign(static_cast<size_t>(n) + 1, L'\0');
        n = GetFullPathNameW(path.c_str(), static_cast<DWORD>(full.size()), full.data(), nullptr);
    }
    if (n == 0) return makeError(ErrorCode::InvalidArgument, Subsystem::Inventory, "The path could not be resolved.", winErr("GetFullPathNameW", GetLastError()));
    full.resize(n);

    std::wstring root(full.size() + 8, L'\0');
    if (!GetVolumePathNameW(full.c_str(), root.data(), static_cast<DWORD>(root.size())))
        return makeError(ErrorCode::NotFound, Subsystem::Inventory, "The volume holding that path could not be found.", winErr("GetVolumePathNameW", GetLastError()));
    root.resize(wcslen(root.c_str()));

    VolumeMapping m;
    m.volumeRoot = root;
    m.driveType = GetDriveTypeW(root.c_str());
    wchar_t guid[64]{};
    if (GetVolumeNameForVolumeMountPointW(root.c_str(), guid, 64)) m.volumeGuidPath = guid;

    std::wstring display = root;
    if (display.rfind(L"\\\\?\\", 0) == 0) display = display.substr(4);
    if (display.size() >= 2 && display[1] == L':') m.volumeLabel = wideToUtf8(display.substr(0, 2));
    else m.volumeLabel = wideToUtf8(display);
    return m;
}

}  // namespace

// ---- Pure helpers --------------------------------------------------------------------------------------------------

std::string pcieLinkText(unsigned speedEncoding, unsigned width) {
    static constexpr const char* kGen[] = {"", "1.0", "2.0", "3.0", "4.0", "5.0", "6.0"};
    if (speedEncoding < 1 || speedEncoding >= std::size(kGen) || width == 0 || width > 32) return {};
    return std::string("PCIe ") + kGen[speedEncoding] + " x" + std::to_string(width);
}

std::string storageBusTypeName(unsigned code) {
    switch (code) {
        case BusTypeScsi: return "SCSI";
        case BusTypeAtapi: return "ATAPI";
        case BusTypeAta: return "ATA";
        case BusType1394: return "IEEE 1394";
        case BusTypeSsa: return "SSA";
        case BusTypeFibre: return "Fibre Channel";
        case BusTypeUsb: return "USB";
        case BusTypeRAID: return "RAID";
        case BusTypeiScsi: return "iSCSI";
        case BusTypeSas: return "SAS";
        case BusTypeSata: return "SATA";
        case BusTypeSd: return "SD";
        case BusTypeMmc: return "MMC";
        case BusTypeVirtual: return "Virtual";
        case BusTypeFileBackedVirtual: return "File-backed virtual";
        case BusTypeSpaces: return "Storage Spaces";
        case BusTypeNvme: return "NVMe";
        case BusTypeSCM: return "SCM";
        case BusTypeUfs: return "UFS";
        default: return {};
    }
}

ExtentClassification classifyDiskExtents(const std::vector<unsigned>& extentDiskNumbers) {
    ExtentClassification c;
    std::set<unsigned> distinct(extentDiskNumbers.begin(), extentDiskNumbers.end());
    c.disks.assign(distinct.begin(), distinct.end());
    if (extentDiskNumbers.empty()) {
        c.layout = ExtentLayout::None;
        c.note = "the volume reported no disk extents";
    } else if (distinct.size() > 1) {
        c.layout = ExtentLayout::MultipleDisks;
        std::string list;
        for (unsigned d : c.disks) list += (list.empty() ? "" : ", ") + std::to_string(d);
        c.note = "the volume spans " + std::to_string(distinct.size()) + " physical disks (" + list + "): spanned, striped, RAID or Storage Spaces; no single backing device is claimed";
    } else if (extentDiskNumbers.size() > 1) {
        c.layout = ExtentLayout::SingleDiskManyExtents;
        c.note = "volume has " + std::to_string(extentDiskNumbers.size()) + " extents, all on PhysicalDrive" + std::to_string(c.disks.front());
    } else {
        c.layout = ExtentLayout::SingleDisk;
        c.note = "single extent on PhysicalDrive" + std::to_string(c.disks.front());
    }
    return c;
}

std::wstring withLongPathPrefix(const std::wstring& p) {
    if (p.size() < 248 || p.rfind(L"\\\\?\\", 0) == 0 || p.rfind(L"\\\\.\\", 0) == 0) return p;
    if (p.size() >= 3 && p[1] == L':' && (p[2] == L'\\' || p[2] == L'/')) return L"\\\\?\\" + p;
    if (p.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + p.substr(2);
    return p;
}

// ---- StorageProbe --------------------------------------------------------------------------------------------------

Result<StorageInfo> StorageProbe::describePath(const std::wstring& path) {
    LUDORIS_TRY(mapped, mapPathToVolume(path));
    const VolumeMapping& vol = mapped.value();

    StorageInfo info;
    info.volume = vol.volumeLabel;

    // Free/total bytes (bytes available to the calling user; quotas can make this smaller than the raw free space).
    {
        ULARGE_INTEGER avail{}, total{}, totalFree{};
        if (GetDiskFreeSpaceExW(vol.volumeRoot.c_str(), &avail, &total, &totalFree)) {
            info.volumeTotalBytes = ByteCount{static_cast<std::int64_t>(total.QuadPart)};
            info.volumeFreeBytes = ByteCount{static_cast<std::int64_t>(avail.QuadPart)};
            info.volumeSpaceStatus = MetricStatus::Ok;
            info.volumeSpaceReason = "GetDiskFreeSpaceExW; free = bytes available to the calling user";
        } else {
            const DWORD err = GetLastError();
            info.volumeSpaceStatus = statusFromWin32(err);
            info.volumeSpaceReason = winErr("GetDiskFreeSpaceExW", err);
        }
    }

    auto setAllMissing = [&](MetricStatus st, const std::string& why) {
        const auto src = source("storage.mapping");
        info.deviceModel = Measured<std::string>::missing(st, why, src);
        info.busType = Measured<std::string>::missing(st, why, src);
        info.mediaType = Measured<std::string>::missing(st, why, src);
        info.deviceCapacityBytes = Measured<std::int64_t>::missing(st, why, src);
        info.linkNegotiated = Measured<std::string>::missing(st, why, src);
        info.linkMaximum = Measured<std::string>::missing(st, why, src);
        info.physicalDriveNumber = Measured<int>::missing(st, why, src);
        info.mappingStatus = st;
        info.mappingNote = why;
    };

    if (vol.driveType == DRIVE_REMOTE) {
        setAllMissing(MetricStatus::Unsupported, "the path is on a network volume; there is no local physical device to map");
        return info;
    }
    if (vol.volumeGuidPath.empty()) {
        setAllMissing(MetricStatus::NotCollected, "the volume has no volume GUID path, so its disk extents cannot be queried");
        return info;
    }

    // Volume -> disk extents. Access 0 is enough for this IOCTL.
    std::wstring volumeDevice = vol.volumeGuidPath;
    if (!volumeDevice.empty() && volumeDevice.back() == L'\\') volumeDevice.pop_back();
    if (volumeDevice.rfind(L"\\\\?\\", 0) == 0) volumeDevice.replace(0, 4, L"\\\\.\\");
    UniqueHandle volume = openNoAccess(volumeDevice);
    if (!volume) {
        const DWORD err = GetLastError();
        setAllMissing(statusFromWin32(err), winErr("CreateFileW(volume)", err));
        return info;
    }
    std::vector<unsigned char> extentsBuf(1024);
    DWORD returned = 0;
    BOOL ok = DeviceIoControl(volume.get(), IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, extentsBuf.data(), static_cast<DWORD>(extentsBuf.size()), &returned, nullptr);
    if (!ok && GetLastError() == ERROR_MORE_DATA) {
        const auto* partial = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(extentsBuf.data());
        const size_t need = sizeof(VOLUME_DISK_EXTENTS) + sizeof(DISK_EXTENT) * std::min<DWORD>(partial->NumberOfDiskExtents, 4096);
        extentsBuf.assign(std::max(need, extentsBuf.size() * 2), 0);
        ok = DeviceIoControl(volume.get(), IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, nullptr, 0, extentsBuf.data(), static_cast<DWORD>(extentsBuf.size()), &returned, nullptr);
    }
    if (!ok) {
        const DWORD err = GetLastError();
        setAllMissing(statusFromWin32(err), winErr("IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS", err) + " (volume may not be backed by a basic physical disk)");
        return info;
    }
    const auto* extents = reinterpret_cast<const VOLUME_DISK_EXTENTS*>(extentsBuf.data());
    const DWORD extentCount = extents->NumberOfDiskExtents;
    const size_t maxFit = (returned >= sizeof(VOLUME_DISK_EXTENTS) - sizeof(DISK_EXTENT)) ? (returned - (sizeof(VOLUME_DISK_EXTENTS) - sizeof(DISK_EXTENT))) / sizeof(DISK_EXTENT) : 0;
    if (extentCount == 0 || extentCount > maxFit) {
        setAllMissing(MetricStatus::Invalid, "the volume reported an inconsistent number of disk extents (" + std::to_string(extentCount) + ")");
        return info;
    }
    std::vector<unsigned> extentDisks;
    for (DWORD i = 0; i < extentCount; ++i) extentDisks.push_back(extents->Extents[i].DiskNumber);
    const ExtentClassification layout = classifyDiskExtents(extentDisks);
    if (layout.layout == ExtentLayout::MultipleDisks) {
        setAllMissing(MetricStatus::Ambiguous, layout.note);
        return info;
    }

    const unsigned diskNumber = layout.disks.front();
    info.physicalDriveNumber = Measured<int>::ok(static_cast<int>(diskNumber), source("ioctl.volume_disk_extents"));
    info.mappingStatus = MetricStatus::Ok;
    info.mappingNote = layout.note;

    UniqueHandle drive = openNoAccess(L"\\\\.\\PhysicalDrive" + std::to_wstring(diskNumber));
    if (!drive) {
        const DWORD err = GetLastError();
        const std::string why = winErr("CreateFileW(PhysicalDrive)", err);
        const auto src = source("storage.physical_drive");
        const MetricStatus st = statusFromWin32(err);
        info.deviceModel = Measured<std::string>::missing(st, why, src);
        info.busType = Measured<std::string>::missing(st, why, src);
        info.mediaType = Measured<std::string>::missing(st, why, src);
        info.deviceCapacityBytes = Measured<std::int64_t>::missing(st, why, src);
        info.linkNegotiated = Measured<std::string>::missing(st, why, src);
        info.linkMaximum = Measured<std::string>::missing(st, why, src);
        return info;
    }

    const DescriptorFacts desc = queryDescriptor(drive.get());
    info.deviceModel = desc.model;
    info.busType = desc.busType;
    info.mediaType = queryMediaType(drive.get());
    info.deviceCapacityBytes = queryCapacity(drive.get());

    if (desc.busTypeKnown && desc.busTypeCode == BusTypeNvme) {
        const LinkFacts link = queryNvmeLink(diskNumber);
        info.linkNegotiated = link.negotiated;
        info.linkMaximum = link.maximum;
    } else {
        const std::string why = desc.busTypeKnown ? "PCIe link properties are reported for NVMe devices only (bus type " + (desc.busType.hasValue() ? *desc.busType.value : std::string("unknown")) + ")"
                                                  : "bus type unknown, so no link query was attempted";
        info.linkNegotiated = Measured<std::string>::missing(MetricStatus::Unsupported, why, source("cfgmgr32.pci_link"));
        info.linkMaximum = Measured<std::string>::missing(MetricStatus::Unsupported, why, source("cfgmgr32.pci_link"));
    }
    return info;
}

std::vector<StorageInfo> StorageProbe::describeFixedVolumes() {
    std::vector<StorageInfo> out;
    std::wstring drives(512, L'\0');
    DWORD n = GetLogicalDriveStringsW(static_cast<DWORD>(drives.size()), drives.data());
    if (n >= drives.size()) {
        drives.assign(static_cast<size_t>(n) + 1, L'\0');
        n = GetLogicalDriveStringsW(static_cast<DWORD>(drives.size()), drives.data());
    }
    for (const wchar_t* p = drives.c_str(); n > 0 && *p; p += wcslen(p) + 1) {
        if (GetDriveTypeW(p) != DRIVE_FIXED) continue;
        auto info = describePath(p);
        if (info) out.push_back(std::move(info.value()));
    }
    return out;
}

}  // namespace ludoris::inventory
