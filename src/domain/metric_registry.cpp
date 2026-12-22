#include "metric_registry.h"

#include <array>

namespace ludoris {

namespace {
using S = MetricScope;
constexpr std::array kMetrics = {
    // Process (the verified target process only)
    MetricDef{"process.cpu.core_equivalents", "core_equivalents", S::Process, "Process CPU time delta / elapsed (GetProcessTimes)"},
    MetricDef{"process.cpu.percent_of_capacity", "percent", S::Process, "Process CPU as a percentage of all logical processors"},
    MetricDef{"process.mem.working_set_bytes", "bytes", S::Process, "Resident pages including shared (WorkingSetSize)"},
    MetricDef{"process.mem.private_bytes", "bytes", S::Process, "Private committed bytes (PrivateUsage)"},
    MetricDef{"process.mem.page_fault_count", "count", S::Process, "Monotonic page-fault counter; mixes soft and hard faults"},
    MetricDef{"process.io.read_bytes_per_s", "bytes_per_s", S::Process, "Process read bytes (GetProcessIoCounters); not physical disk reads"},
    MetricDef{"process.io.write_bytes_per_s", "bytes_per_s", S::Process, "Process write bytes (GetProcessIoCounters); not physical disk writes"},
    MetricDef{"process.io.read_ops_per_s", "ops_per_s", S::Process, "Process read operations per second"},
    MetricDef{"process.io.write_ops_per_s", "ops_per_s", S::Process, "Process write operations per second"},
    MetricDef{"process.gpu.engine_util_percent", "percent", S::Process, "OS-reported GPU engine utilization for the process (PDH GPU Engine)"},
    MetricDef{"process.gpu.mem_dedicated_bytes", "bytes", S::Process, "OS-reported dedicated GPU memory for the process (PDH GPU Process Memory)"},
    MetricDef{"process.gpu.mem_shared_bytes", "bytes", S::Process, "OS-reported shared GPU memory for the process (PDH GPU Process Memory)"},
    // System
    MetricDef{"system.cpu.percent", "percent", S::System, "System CPU busy across all logical processors"},
    MetricDef{"system.mem.available_bytes", "bytes", S::System, "Available physical memory"},
    MetricDef{"system.mem.commit_bytes", "bytes", S::System, "Total committed memory"},
    MetricDef{"system.mem.commit_limit_bytes", "bytes", S::System, "System commit limit"},
    // Storage (mapped physical disk or volume)
    MetricDef{"storage.read_bytes_per_s", "bytes_per_s", S::Device, "Mapped physical disk read throughput (PDH)"},
    MetricDef{"storage.avg_read_latency_s", "seconds", S::Device, "Mapped physical disk average read latency (PDH)"},
    MetricDef{"storage.queue_length", "count", S::Device, "Mapped physical disk current queue length (PDH)"},
    // GPU device (board level; not game-exclusive)
    MetricDef{"gpu.util_percent", "percent", S::Device, "NVML device GPU utilization"},
    MetricDef{"gpu.mem_util_percent", "percent", S::Device, "NVML device memory-controller utilization"},
    MetricDef{"gpu.mem_used_bytes", "bytes", S::Device, "NVML device memory used (all processes)"},
    MetricDef{"gpu.mem_total_bytes", "bytes", S::Device, "NVML device memory total"},
    MetricDef{"gpu.temperature_c", "celsius", S::Device, "NVML GPU temperature"},
    MetricDef{"gpu.clock_graphics_mhz", "mhz", S::Device, "NVML graphics clock"},
    MetricDef{"gpu.clock_memory_mhz", "mhz", S::Device, "NVML memory clock"},
    MetricDef{"gpu.clock_sm_mhz", "mhz", S::Device, "NVML SM clock"},
    MetricDef{"gpu.power_mw", "milliwatts", S::Device, "NVML board power draw"},
    MetricDef{"gpu.clock_event_reasons", "bitmask", S::Device, "NVML current clock event (throttle) reason bits"},
    MetricDef{"gpu.pcie_generation_current", "generation", S::Device, "Current negotiated PCIe generation (power-state dependent)"},
    MetricDef{"gpu.pcie_width_current", "lanes", S::Device, "Current negotiated PCIe link width"},
    MetricDef{"gpu.pcie_tx_kb_per_s", "kb_per_s", S::Device, "NVML PCIe transmit throughput (device level)"},
    MetricDef{"gpu.pcie_rx_kb_per_s", "kb_per_s", S::Device, "NVML PCIe receive throughput (device level)"},
    MetricDef{"adapter.gpu.mem_dedicated_bytes", "bytes", S::Device, "OS-reported device-aggregate dedicated GPU memory (PDH GPU Adapter Memory)"},
    MetricDef{"adapter.gpu.mem_shared_bytes", "bytes", S::Device, "OS-reported device-aggregate shared GPU memory (PDH GPU Adapter Memory)"},
};
}  // namespace

std::span<const MetricDef> allMetrics() { return kMetrics; }

const MetricDef* findMetric(std::string_view id) {
    for (const auto& m : kMetrics) {
        if (m.id == id) return &m;
    }
    return nullptr;
}

}  // namespace ludoris
