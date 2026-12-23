# Elevated run

- Started: 2026-12-22 23:58:37 UTC
- Script: tools/elevated-setup.ps1, preset x64-debug, elevated terminal opened by the user
- User names, machine name and profile paths are redacted.

## Results

- group: already a member
- capture_real ctest exit code: 8
- elevated capture exit code: 0
- leftover ETW sessions: none

## Log

```text
Group 'Performance Log Users': the user is already a member.

== capture_real tests (elevated token) ==

      Start 597: SensorSamplerRealTest.SamplesThisTestProcessForFiveSecondsAtOneHertz
20/25 Test #597: SensorSamplerRealTest.SamplesThisTestProcessForFiveSecondsAtOneHertz ................   Passed    5.40 sec
      Start 598: SensorSamplerRealTest.SteadyStateOverheadStaysBelowHalfAPercentOfOneCore
21/25 Test #598: SensorSamplerRealTest.SteadyStateOverheadStaysBelowHalfAPercentOfOneCore ............   Passed   26.11 sec
      Start 599: SensorSamplerRealTest.PcieThroughputIsOptInAndReadAtMostOncePerConfiguredInterval
22/25 Test #599: SensorSamplerRealTest.PcieThroughputIsOptInAndReadAtMostOncePerConfiguredInterval ...   Passed    3.32 sec
      Start 600: SensorSamplerRealTest.ProcessExitTurnsProcessReadingsIntoLostSamples
23/25 Test #600: SensorSamplerRealTest.ProcessExitTurnsProcessReadingsIntoLostSamples ................   Passed    3.61 sec
      Start 601: SensorSamplerRealTest.RendererOnTheRtx5090IsAttributedAndShowsEngineActivity
24/25 Test #601: SensorSamplerRealTest.RendererOnTheRtx5090IsAttributedAndShowsEngineActivity ........   Passed   12.32 sec
      Start 602: SensorSamplerRealTest.RendererOnTheIntegratedGpuIsNotNvidiaAndLeavesTheRtxIdle
25/25 Test #602: SensorSamplerRealTest.RendererOnTheIntegratedGpuIsNotNvidiaAndLeavesTheRtxIdle ......   Passed   14.74 sec

88% tests passed, 3 tests failed out of 25

Label Time Summary:
capture_real    =  96.30 sec*proc (25 tests)

Total Test time (real) =  96.98 sec

The following tests did not run:
	579 - EtwNoRightsRealTest.TierUIsDeniedVerbatimWithNoSessionLeftBehind (Skipped)
	580 - EtwNoRightsRealTest.ANonElevatedKernelTierAttemptIsDeniedAndNotRetried (Skipped)
	581 - EtwNoRightsRealTest.DestroyingAProviderThatNeverStartedLeavesNothing (Skipped)
	582 - EtwNoRightsRealTest.TheDisclosureIsStillRequired (Skipped)
	585 - EtwRightsRealTest.ANonElevatedKernelTierIsDeniedWhileTierUKeepsWorking (Skipped)

The following tests FAILED:
	583 - EtwRightsRealTest.TierUAttributesKnownFileIoToTheTargetOnly (Failed) capture_real
	586 - EtwRightsRealTest.TierKMeasuresPerThreadCpuOfABusyWorker (Failed) capture_real
	596 - PresentMonRightsTest.RestrictedTokenWithoutTheTracingGroupsIsRightsDenied (Failed) capture_real
ctest.exe : Errors while running CTest
At <repo>\tools\elevated-setup.ps1:104 char:13
+ $ctestOut = & ctest --test-dir $build -L 'capture_real' --output-on-f ...
+             ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
    + CategoryInfo          : NotSpecified: (Errors while running CTest:String) [], RemoteException
    + FullyQualifiedErrorId : NativeCommandError
 


== elevated baseline + detailed capture of the test renderer ==
game added: dbd03cfe-582a-4d47-aa5b-9016001b90ab
capture exit code: 0
{
  "command": "capture start",
  "data": {
    "adapterAttribution": "verified",
    "cleanup": {
      "finalize": {
        "events": 3,
        "frames": 3627,
        "rawRetained": false,
        "sensorSamples": 14150,
        "stagingRemoved": true,
        "streams": 3
      },
      "forcedProviderStop": false,
      "framesAccepted": 3627,
      "framesQueueDropped": 0,
      "providers": {
        "detailed_etw": {
          "detail": {
            "aggregator": {
              "binForcedFinalizations": 0,
              "cpuSamples": 594,
              "cpuStateMismatches": 0,
              "eventsAccepted": 4730,
              "eventsDroppedNotTarget": 716628,
              "eventsLate": 0,
              "eventsSeen": 721358,
              "ioFromKernel": {
                "diskReadBytes": 0,
                "diskWriteBytes": 0,
                "fileBytes": 56126,
                "fileOps": 24
              },
              "ioFromManifest": {
                "diskReadBytes": 0,
                "diskWriteBytes": 0,
                "fileBytes": 56126,
                "fileOps": 24
              },
              "outOfOrderClamped": 0,
              "rowsDropped": 0,
              "rowsProduced": 13379,
              "threadCapDrops": 0
            },
            "buffersLost": 0,
            "cleanup": {
              "join": {},
              "leftover_sessions": [],
              "reason": "stop"
            },
            "decoders": {
              "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                "cachedSchemas": 8,
                "decoded": 28744,
                "ignored": 394,
                "schemaErrors": 0,
                "schemaProblems": [],
                "truncated": 0
              },
              "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                "cachedSchemas": 14,
                "decoded": 692614,
                "ignored": 872459,
                "schemaErrors": 1,
                "schemaProblems": [
                  "Thread CSwitch v5: TdhGetEventInformation returned 1168"
                ],
                "truncated": 0
              }
            },
            "eventsProcessed": 2544791,
            "lostEvents": 0,
            "realTimeBuffersLost": 0,
            "rowsDroppedByBudget": 0,
            "rowsSent": 13379,
            "sessions": {
              "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                "buffersLost": 0,
                "buffersWritten": 588,
                "lostEvents": 0,
                "processTraceResult": 0,
                "realTimeBuffersLost": 0,
                "records": 29138,
                "statsQueried": true,
                "stopWin32": 0
              },
              "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                "buffersLost": 0,
                "buffersWritten": 1382,
                "lostEvents": 0,
                "processTraceResult": 0,
                "realTimeBuffersLost": 0,
                "records": 2515653,
                "statsQueried": true,
                "stopWin32": 0
              }
            },
            "tiers": {
              "K": {
                "attempted": true,
                "stages": [
                  {
                    "stage": "StartTraceW",
                    "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185 (EVENT_TRACE_SYSTEM_LOGGER_MODE)",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "note": "CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS",
                    "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                    "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "stage": "OpenTraceW",
                    "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                    "text": "",
                    "win32": 0
                  }
                ],
                "started": true
              },
              "P": {
                "attempted": true,
                "stages": [
                  {
                    "stage": "AdjustTokenPrivileges(SeSystemProfilePrivilege)",
                    "target": "process token",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "note": "adds PROFILE",
                    "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                    "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                    "text": "",
                    "win32": 0
                  }
                ],
                "started": true
              },
              "U": {
                "attempted": true,
                "stages": [
                  {
                    "stage": "StartTraceW",
                    "target": "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "note": "pid filter applied",
                    "stage": "EnableTraceEx2",
                    "target": "Microsoft-Windows-Kernel-File",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "stage": "EnableTraceEx2",
                    "target": "Microsoft-Windows-Kernel-Disk",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "stage": "EnableTraceEx2",
                    "target": "Microsoft-Windows-Kernel-Process",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "stage": "EnableTraceEx2",
                    "target": "Microsoft-Windows-Kernel-Memory",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "stage": "OpenTraceW",
                    "target": "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                    "text": "",
                    "win32": 0
                  }
                ],
                "started": true
              }
            }
          },
          "forced": false
        },
        "presentmon": {
          "detail": {
            "etwSession": "Ludoris-PM-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
            "stats": {
              "etw_session_name": "Ludoris-PM-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
              "exit_code": 0,
              "forced_stop": false,
              "ingest": {
                "bytes_read": 338877,
                "discarded_tail_records": 0,
                "dropped_presents": 0,
                "duplicate_rows_dropped": 0,
                "foreign_process_rows": 0,
                "frames_app_frame": 1209,
                "frames_app_present": 1209,
                "frames_displayed": 1209,
                "invalid_durations": 0,
                "layout": "default",
                "na_counts": {
                  "between_simulation_start": 1209
                },
                "oversized_records": 0,
                "parse_errors": 0,
                "presents_seen": 1209,
                "qpc_regressions": 0,
                "rows_read": 1209,
                "schema_error": null,
                "simulation_start_nonzero": 0,
                "simulation_start_numeric": 0,
                "unused_columns": [
                  "SyncInterval",
                  "PresentFlags",
                  "AllowsTearing",
                  "PresentMode",
                  "MsInPresentAPI",
                  "MsRenderPresentLatency",
                  "CPUStartQPC",
                  "MsGPULatency",
                  "MsGPUTime",
                  "MsAnimationError",
                  "AnimationTime",
                  "MsFlipDelay"
                ],
                "utf16_detected": false,
                "zero_as_missing": 0
              },
              "raw_retention_failed": false,
              "shutdown_latency_ms": 82,
              "start_confirmed_by_etw": true,
              "state": "stopped",
              "stderr_tail": ""
            },
            "stop": {
              "etwSessionLeftOver": false,
              "kind": "graceful",
              "note": "",
              "processExitLatencyMs": 82,
              "shutdownLatencyMs": 82
            },
            "streams": {
              "recommendation": {
                "candidates": [],
                "reason": "the busiest stream by sustained presents",
                "status": "recommended",
                "stream": "45084:0x2953e9fb830"
              },
              "selected": null,
              "streams": [
                {
                  "dropped_presents": 0,
                  "first_qpc": 54122195460,
                  "key": "45084:0x2953e9fb830",
                  "last_qpc": 54323531500,
                  "pid": 45084,
                  "runtime": "DXGI",
                  "sustained_presents": 562,
                  "swapchain": "0x2953e9fb830",
                  "total_presents": 1209
                }
              ],
              "window_seconds": 10
            }
          },
          "forced": false
        },
        "sensors": {
          "detail": {
            "attribution": {
              "evidence": {
                "adapters_known": [
                  {
                    "adapter_key": "pci:0000:01:00.0",
                    "luid": "0x0000000000014074",
                    "name": "NVIDIA GeForce RTX 5090",
                    "vendor": "nvidia"
                  },
                  {
                    "adapter_key": "pci:0000:79:00.0",
                    "luid": "0x0000000000017389",
                    "name": "AMD Radeon(TM) Graphics",
                    "vendor": "amd"
                  }
                ],
                "adapters_seen": [
                  {
                    "adapter_key": "pci:0000:01:00.0",
                    "confirmed_active": true,
                    "engines": [
                      {
                        "avg_percent": 28.402088880408016,
                        "counts_for_attribution": true,
                        "engine_type": "3d",
                        "peak_percent": 30.199127434893853,
                        "ticks_active": 20
                      },
                      {
                        "avg_percent": 0.010812813962950795,
                        "counts_for_attribution": false,
                        "engine_type": "copy",
                        "peak_percent": 0.01252688832094108,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "jpeg_decode_3",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "ofa_0",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "security",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "security_1",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "videodecode",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "videoencode",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      },
                      {
                        "avg_percent": 0.0,
                        "counts_for_attribution": false,
                        "engine_type": "vr",
                        "peak_percent": 0.0,
                        "ticks_active": 0
                      }
                    ],
                    "luid": "0x0000000000014074",
                    "max_consecutive_active_ticks": 20,
                    "name": "NVIDIA GeForce RTX 5090",
                    "selected": true,
                    "ticks_active": 20,
                    "vendor": "nvidia",
                    "vendor_id": 4318
                  }
                ],
                "evaluated_at_ns": 20233183700,
                "final": true,
                "min_consecutive_active_ticks": 3,
                "reason": "the process used 3D or compute only on the selected NVIDIA adapter",
                "reevaluate_every_ticks": 10,
                "selected_adapter_key": "pci:0000:01:00.0",
                "selected_luid": "0x0000000000014074",
                "status": "verified",
                "ticks_observed": 21
              },
              "status": "verified"
            },
            "interval_ms": 1000,
            "max_sampling_duration_ms": 4.8179,
            "median_sampling_duration_ms": 1.679,
            "missed_ticks": 0,
            "open_ms": 3.217,
            "p95_sampling_duration_ms": 4.7379,
            "pdh_read_max_ms": 4.0302,
            "pdh_read_median_ms": 0.6323,
            "pdh_wildcard_expansions": 2,
            "running": true,
            "sampler_thread_cpu_percent_of_one_core": 0.15579645160195446,
            "sampler_thread_cpu_seconds": 0.03125,
            "samples_by_status": {
              "not_collected": 11,
              "ok": 760
            },
            "samples_total": 771,
            "sources": {
              "disk_number": 1,
              "logical_processors": 32,
              "nvml_device_index": 0,
              "pdh_counter_sets": [
                "GPU Engine",
                "GPU Process Memory",
                "GPU Adapter Memory",
                "PhysicalDisk"
              ],
              "pdh_expansions": 2,
              "process_memory_counters": "PROCESS_MEMORY_COUNTERS_EX2 with PROCESS_MEMORY_COUNTERS_EX fallback",
              "volume": "C:"
            },
            "steady_state_cpu_percent_by_cycles": 0.20009064294811274,
            "steady_state_cpu_percent_of_one_core": 0.1558252903798053,
            "steady_state_cpu_seconds": 0.03125,
            "steady_state_cycles": 172546960,
            "ticks": 21
          },
          "forced": false
        }
      },
      "released": [
        "detailed_etw: etw-session:Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
        "detailed_etw: etw-consumer-thread:Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
        "detailed_etw: etw-session:Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
        "detailed_etw: etw-consumer-thread:Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
        "detailed_etw: etw-flusher-thread",
        "sensors: sensor sampler thread joined",
        "sensors: high-resolution waitable timer closed",
        "sensors: stop event closed",
        "sensors: PDH queries and counters closed",
        "presentmon: PresentMon helper process and job released",
        "presentmon: ETW session Ludoris-PM-70daa67c-52d5-4b5e-b3a3-16f8b13ed185 stopped",
        "spool writer thread joined"
      ],
      "sensorsQueueDropped": 0,
      "spoolBytes": 819502
    },
    "completeness": "complete",
    "finalize": {
      "events": 3,
      "frames": 3627,
      "rawRetained": false,
      "sensorSamples": 14150,
      "stagingRemoved": true,
      "streams": 3
    },
    "sessionId": "70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
    "state": "completed",
    "stopReason": "record_limit"
  },
  "ok": true,
  "schema": "ludoris.cli/1.0"
}

ludoris-cli.exe : capture: armed
At <repo>\tools\elevated-setup.ps1:122 char:15
+ ...   $capOut = & $cli --data-dir $dataDir capture start --game $gameId - ...
+                 ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
    + CategoryInfo          : NotSpecified: (capture: armed:String) [], RemoteException
    + FullyQualifiedErrorId : NativeCommandError
 
Armed. Start the game yourself; Ludoris never launches it. Press Ctrl+C to stop.
capture: recording (pid 45084)
capture: stopping (pid 45084)
capture: finalizing (pid 45084)
capture: completed (pid 45084)

-- stored session --
{
  "command": "sessions show",
  "data": {
    "activeDurationNs": 20352630600,
    "adapterKey": "pci:0000:01:00.0",
    "buildId": null,
    "captureProfile": {
      "cleanup": {
        "forcedProviderStop": false,
        "framesAccepted": 3627,
        "framesQueueDropped": 0,
        "providers": {
          "detailed_etw": {
            "detail": {
              "aggregator": {
                "binForcedFinalizations": 0,
                "cpuSamples": 594,
                "cpuStateMismatches": 0,
                "eventsAccepted": 4730,
                "eventsDroppedNotTarget": 716628,
                "eventsLate": 0,
                "eventsSeen": 721358,
                "ioFromKernel": {
                  "diskReadBytes": 0,
                  "diskWriteBytes": 0,
                  "fileBytes": 56126,
                  "fileOps": 24
                },
                "ioFromManifest": {
                  "diskReadBytes": 0,
                  "diskWriteBytes": 0,
                  "fileBytes": 56126,
                  "fileOps": 24
                },
                "outOfOrderClamped": 0,
                "rowsDropped": 0,
                "rowsProduced": 13379,
                "threadCapDrops": 0
              },
              "buffersLost": 0,
              "cleanup": {
                "join": {},
                "leftover_sessions": [],
                "reason": "stop"
              },
              "decoders": {
                "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                  "cachedSchemas": 8,
                  "decoded": 28744,
                  "ignored": 394,
                  "schemaErrors": 0,
                  "schemaProblems": [],
                  "truncated": 0
                },
                "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                  "cachedSchemas": 14,
                  "decoded": 692614,
                  "ignored": 872459,
                  "schemaErrors": 1,
                  "schemaProblems": [
                    "Thread CSwitch v5: TdhGetEventInformation returned 1168"
                  ],
                  "truncated": 0
                }
              },
              "eventsProcessed": 2544791,
              "lostEvents": 0,
              "realTimeBuffersLost": 0,
              "rowsDroppedByBudget": 0,
              "rowsSent": 13379,
              "sessions": {
                "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                  "buffersLost": 0,
                  "buffersWritten": 588,
                  "lostEvents": 0,
                  "processTraceResult": 0,
                  "realTimeBuffersLost": 0,
                  "records": 29138,
                  "statsQueried": true,
                  "stopWin32": 0
                },
                "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185": {
                  "buffersLost": 0,
                  "buffersWritten": 1382,
                  "lostEvents": 0,
                  "processTraceResult": 0,
                  "realTimeBuffersLost": 0,
                  "records": 2515653,
                  "statsQueried": true,
                  "stopWin32": 0
                }
              },
              "tiers": {
                "K": {
                  "attempted": true,
                  "stages": [
                    {
                      "stage": "StartTraceW",
                      "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185 (EVENT_TRACE_SYSTEM_LOGGER_MODE)",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "note": "CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS",
                      "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                      "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "stage": "OpenTraceW",
                      "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                      "text": "",
                      "win32": 0
                    }
                  ],
                  "started": true
                },
                "P": {
                  "attempted": true,
                  "stages": [
                    {
                      "stage": "AdjustTokenPrivileges(SeSystemProfilePrivilege)",
                      "target": "process token",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "note": "adds PROFILE",
                      "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                      "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                      "text": "",
                      "win32": 0
                    }
                  ],
                  "started": true
                },
                "U": {
                  "attempted": true,
                  "stages": [
                    {
                      "stage": "StartTraceW",
                      "target": "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "note": "pid filter applied",
                      "stage": "EnableTraceEx2",
                      "target": "Microsoft-Windows-Kernel-File",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "stage": "EnableTraceEx2",
                      "target": "Microsoft-Windows-Kernel-Disk",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "stage": "EnableTraceEx2",
                      "target": "Microsoft-Windows-Kernel-Process",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "stage": "EnableTraceEx2",
                      "target": "Microsoft-Windows-Kernel-Memory",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "stage": "OpenTraceW",
                      "target": "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                      "text": "",
                      "win32": 0
                    }
                  ],
                  "started": true
                }
              }
            },
            "forced": false
          },
          "presentmon": {
            "detail": {
              "etwSession": "Ludoris-PM-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
              "stats": {
                "etw_session_name": "Ludoris-PM-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                "exit_code": 0,
                "forced_stop": false,
                "ingest": {
                  "bytes_read": 338877,
                  "discarded_tail_records": 0,
                  "dropped_presents": 0,
                  "duplicate_rows_dropped": 0,
                  "foreign_process_rows": 0,
                  "frames_app_frame": 1209,
                  "frames_app_present": 1209,
                  "frames_displayed": 1209,
                  "invalid_durations": 0,
                  "layout": "default",
                  "na_counts": {
                    "between_simulation_start": 1209
                  },
                  "oversized_records": 0,
                  "parse_errors": 0,
                  "presents_seen": 1209,
                  "qpc_regressions": 0,
                  "rows_read": 1209,
                  "schema_error": null,
                  "simulation_start_nonzero": 0,
                  "simulation_start_numeric": 0,
                  "unused_columns": [
                    "SyncInterval",
                    "PresentFlags",
                    "AllowsTearing",
                    "PresentMode",
                    "MsInPresentAPI",
                    "MsRenderPresentLatency",
                    "CPUStartQPC",
                    "MsGPULatency",
                    "MsGPUTime",
                    "MsAnimationError",
                    "AnimationTime",
                    "MsFlipDelay"
                  ],
                  "utf16_detected": false,
                  "zero_as_missing": 0
                },
                "raw_retention_failed": false,
                "shutdown_latency_ms": 82,
                "start_confirmed_by_etw": true,
                "state": "stopped",
                "stderr_tail": ""
              },
              "stop": {
                "etwSessionLeftOver": false,
                "kind": "graceful",
                "note": "",
                "processExitLatencyMs": 82,
                "shutdownLatencyMs": 82
              },
              "streams": {
                "recommendation": {
                  "candidates": [],
                  "reason": "the busiest stream by sustained presents",
                  "status": "recommended",
                  "stream": "45084:0x2953e9fb830"
                },
                "selected": null,
                "streams": [
                  {
                    "dropped_presents": 0,
                    "first_qpc": 54122195460,
                    "key": "45084:0x2953e9fb830",
                    "last_qpc": 54323531500,
                    "pid": 45084,
                    "runtime": "DXGI",
                    "sustained_presents": 562,
                    "swapchain": "0x2953e9fb830",
                    "total_presents": 1209
                  }
                ],
                "window_seconds": 10
              }
            },
            "forced": false
          },
          "sensors": {
            "detail": {
              "attribution": {
                "evidence": {
                  "adapters_known": [
                    {
                      "adapter_key": "pci:0000:01:00.0",
                      "luid": "0x0000000000014074",
                      "name": "NVIDIA GeForce RTX 5090",
                      "vendor": "nvidia"
                    },
                    {
                      "adapter_key": "pci:0000:79:00.0",
                      "luid": "0x0000000000017389",
                      "name": "AMD Radeon(TM) Graphics",
                      "vendor": "amd"
                    }
                  ],
                  "adapters_seen": [
                    {
                      "adapter_key": "pci:0000:01:00.0",
                      "confirmed_active": true,
                      "engines": [
                        {
                          "avg_percent": 28.402088880408016,
                          "counts_for_attribution": true,
                          "engine_type": "3d",
                          "peak_percent": 30.199127434893853,
                          "ticks_active": 20
                        },
                        {
                          "avg_percent": 0.010812813962950795,
                          "counts_for_attribution": false,
                          "engine_type": "copy",
                          "peak_percent": 0.01252688832094108,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "jpeg_decode_3",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "ofa_0",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "security",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "security_1",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "videodecode",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "videoencode",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        },
                        {
                          "avg_percent": 0.0,
                          "counts_for_attribution": false,
                          "engine_type": "vr",
                          "peak_percent": 0.0,
                          "ticks_active": 0
                        }
                      ],
                      "luid": "0x0000000000014074",
                      "max_consecutive_active_ticks": 20,
                      "name": "NVIDIA GeForce RTX 5090",
                      "selected": true,
                      "ticks_active": 20,
                      "vendor": "nvidia",
                      "vendor_id": 4318
                    }
                  ],
                  "evaluated_at_ns": 20233183700,
                  "final": true,
                  "min_consecutive_active_ticks": 3,
                  "reason": "the process used 3D or compute only on the selected NVIDIA adapter",
                  "reevaluate_every_ticks": 10,
                  "selected_adapter_key": "pci:0000:01:00.0",
                  "selected_luid": "0x0000000000014074",
                  "status": "verified",
                  "ticks_observed": 21
                },
                "status": "verified"
              },
              "interval_ms": 1000,
              "max_sampling_duration_ms": 4.8179,
              "median_sampling_duration_ms": 1.679,
              "missed_ticks": 0,
              "open_ms": 3.217,
              "p95_sampling_duration_ms": 4.7379,
              "pdh_read_max_ms": 4.0302,
              "pdh_read_median_ms": 0.6323,
              "pdh_wildcard_expansions": 2,
              "running": true,
              "sampler_thread_cpu_percent_of_one_core": 0.15579645160195446,
              "sampler_thread_cpu_seconds": 0.03125,
              "samples_by_status": {
                "not_collected": 11,
                "ok": 760
              },
              "samples_total": 771,
              "sources": {
                "disk_number": 1,
                "logical_processors": 32,
                "nvml_device_index": 0,
                "pdh_counter_sets": [
                  "GPU Engine",
                  "GPU Process Memory",
                  "GPU Adapter Memory",
                  "PhysicalDisk"
                ],
                "pdh_expansions": 2,
                "process_memory_counters": "PROCESS_MEMORY_COUNTERS_EX2 with PROCESS_MEMORY_COUNTERS_EX fallback",
                "volume": "C:"
              },
              "steady_state_cpu_percent_by_cycles": 0.20009064294811274,
              "steady_state_cpu_percent_of_one_core": 0.1558252903798053,
              "steady_state_cpu_seconds": 0.03125,
              "steady_state_cycles": 172546960,
              "ticks": 21
            },
            "forced": false
          }
        },
        "released": [
          "detailed_etw: etw-session:Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
          "detailed_etw: etw-consumer-thread:Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
          "detailed_etw: etw-session:Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
          "detailed_etw: etw-consumer-thread:Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
          "detailed_etw: etw-flusher-thread",
          "sensors: sensor sampler thread joined",
          "sensors: high-resolution waitable timer closed",
          "sensors: stop event closed",
          "sensors: PDH queries and counters closed",
          "presentmon: PresentMon helper process and job released",
          "presentmon: ETW session Ludoris-PM-70daa67c-52d5-4b5e-b3a3-16f8b13ed185 stopped",
          "spool writer thread joined"
        ],
        "sensorsQueueDropped": 0,
        "spoolBytes": 819502
      },
      "maxSpoolBytes": 268435456,
      "recordLimitSeconds": 20,
      "retainRaw": false,
      "sampleIntervalMs": 1000,
      "scopes": {
        "acceptedSystemTraceDisclosure": true,
        "detailedTrace": true,
        "frameTiming": true,
        "hardwareCounters": true,
        "stopOnTargetExit": true
      }
    },
    "clock": {
      "bracket_ticks": 1,
      "origin_qpc_ticks": 54121305708,
      "origin_utc_micros": 1797984017216030,
      "qpc_frequency": 10000000,
      "source": "QueryPerformanceCounter"
    },
    "completeness": "complete",
    "conditions": {
      "cap_mode": "unknown",
      "display_refresh_hz": {
        "source": "unknown",
        "value": null
      },
      "fps_cap": {
        "source": "unknown",
        "value": null
      },
      "frame_generation": {
        "source": "unknown",
        "value": null
      },
      "height": {
        "source": "unknown",
        "value": null
      },
      "quality_preset": {
        "source": "unknown",
        "value": null
      },
      "ray_tracing": {
        "source": "unknown",
        "value": null
      },
      "render_scale": {
        "source": "unknown",
        "value": null
      },
      "route_id": "",
      "route_notes": "",
      "schema": "ludoris.conditions/1.0",
      "selected_segment": null,
      "target_fps": null,
      "upscaler": {
        "source": "unknown",
        "value": null
      },
      "vsync": {
        "source": "unknown",
        "value": null
      },
      "warmup_s": 0.0,
      "width": {
        "source": "unknown",
        "value": null
      }
    },
    "endUtc": 1797984037568660,
    "frameRows": 3627,
    "framesDropped": 0,
    "framesLost": null,
    "framesReceived": 3627,
    "gameId": "dbd03cfe-582a-4d47-aa5b-9016001b90ab",
    "id": "70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
    "kind": "detailed",
    "providerVersions": {
      "detailed_etw": {
        "bin_ms": 10,
        "decoded_events": [
          {
            "classic": false,
            "event": "Kernel-File Read",
            "origin": "manifest",
            "selector": 15
          },
          {
            "classic": false,
            "event": "Kernel-File Write",
            "origin": "manifest",
            "selector": 16
          },
          {
            "classic": false,
            "event": "Kernel-Disk Read",
            "origin": "manifest",
            "selector": 10
          },
          {
            "classic": false,
            "event": "Kernel-Disk Write",
            "origin": "manifest",
            "selector": 11
          },
          {
            "classic": false,
            "event": "Kernel-Process ProcessStop",
            "origin": "manifest",
            "selector": 2
          },
          {
            "classic": false,
            "event": "Kernel-Process ThreadStart",
            "origin": "manifest",
            "selector": 3
          },
          {
            "classic": false,
            "event": "Kernel-Process ThreadStop",
            "origin": "manifest",
            "selector": 4
          },
          {
            "classic": false,
            "event": "Kernel-Memory WorkingSetOutSwap Stop",
            "origin": "manifest",
            "selector": 5
          },
          {
            "classic": true,
            "event": "Thread Start",
            "origin": "kernel",
            "selector": 1
          },
          {
            "classic": true,
            "event": "Thread DCStart",
            "origin": "kernel",
            "selector": 3
          },
          {
            "classic": true,
            "event": "Thread End",
            "origin": "kernel",
            "selector": 2
          },
          {
            "classic": true,
            "event": "Thread DCEnd",
            "origin": "kernel",
            "selector": 4
          },
          {
            "classic": true,
            "event": "Thread CSwitch",
            "origin": "kernel",
            "selector": 36
          },
          {
            "classic": true,
            "event": "Thread ReadyThread",
            "origin": "kernel",
            "selector": 50
          },
          {
            "classic": true,
            "event": "Process End",
            "origin": "kernel",
            "selector": 2
          },
          {
            "classic": true,
            "event": "Process DCEnd",
            "origin": "kernel",
            "selector": 4
          },
          {
            "classic": true,
            "event": "DiskIo Read",
            "origin": "kernel",
            "selector": 10
          },
          {
            "classic": true,
            "event": "DiskIo Write",
            "origin": "kernel",
            "selector": 11
          },
          {
            "classic": true,
            "event": "FileIo Read",
            "origin": "kernel",
            "selector": 67
          },
          {
            "classic": true,
            "event": "FileIo Write",
            "origin": "kernel",
            "selector": 68
          },
          {
            "classic": true,
            "event": "PageFault HardFault",
            "origin": "kernel",
            "selector": 32
          },
          {
            "classic": true,
            "event": "PerfInfo SampledProfile",
            "origin": "kernel",
            "selector": 46
          }
        ],
        "disk_response_time_tick_ns": 100,
        "max_duration_s": 120,
        "max_total_rows": 400000,
        "provider": "detailed_etw",
        "thread_row_cap": 64,
        "tiers": {
          "K": {
            "attempted": true,
            "stages": [
              {
                "stage": "StartTraceW",
                "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185 (EVENT_TRACE_SYSTEM_LOGGER_MODE)",
                "text": "",
                "win32": 0
              },
              {
                "note": "CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS",
                "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                "text": "",
                "win32": 0
              },
              {
                "stage": "OpenTraceW",
                "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                "text": "",
                "win32": 0
              }
            ],
            "started": true
          },
          "P": {
            "attempted": true,
            "stages": [
              {
                "stage": "AdjustTokenPrivileges(SeSystemProfilePrivilege)",
                "target": "process token",
                "text": "",
                "win32": 0
              },
              {
                "note": "adds PROFILE",
                "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                "target": "Ludoris-Kernel-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                "text": "",
                "win32": 0
              }
            ],
            "started": true
          },
          "U": {
            "attempted": true,
            "stages": [
              {
                "stage": "StartTraceW",
                "target": "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                "text": "",
                "win32": 0
              },
              {
                "note": "pid filter applied",
                "stage": "EnableTraceEx2",
                "target": "Microsoft-Windows-Kernel-File",
                "text": "",
                "win32": 0
              },
              {
                "stage": "EnableTraceEx2",
                "target": "Microsoft-Windows-Kernel-Disk",
                "text": "",
                "win32": 0
              },
              {
                "stage": "EnableTraceEx2",
                "target": "Microsoft-Windows-Kernel-Process",
                "text": "",
                "win32": 0
              },
              {
                "stage": "EnableTraceEx2",
                "target": "Microsoft-Windows-Kernel-Memory",
                "text": "",
                "win32": 0
              },
              {
                "stage": "OpenTraceW",
                "target": "Ludoris-Detail-70daa67c-52d5-4b5e-b3a3-16f8b13ed185",
                "text": "",
                "win32": 0
              }
            ],
            "started": true
          }
        }
      },
      "presentmon": {
        "binary": "verified",
        "tool": "PresentMon",
        "version": "2.6.1"
      },
      "sensors": {
        "attribution_min_consecutive_active_ticks": 3,
        "attribution_reevaluate_every_ticks": 10,
        "interval_ms_option": 0,
        "pcie_throughput_every_s": 0,
        "pdh_fast_expand_seconds": 10,
        "pdh_reexpand_seconds": 10,
        "provider": "sensors"
      }
    },
    "sensorRows": 14150,
    "snapshotId": "f7d6957c-cb33-4548-923f-4553e434b9cd",
    "startUtc": 1797984017216030,
    "state": "completed",
    "stopReason": "record_limit",
    "streams": [
      {
        "attribution": {
          "evidence": {
            "adapters_known": [
              {
                "adapter_key": "pci:0000:01:00.0",
                "luid": "0x0000000000014074",
                "name": "NVIDIA GeForce RTX 5090",
                "vendor": "nvidia"
              },
              {
                "adapter_key": "pci:0000:79:00.0",
                "luid": "0x0000000000017389",
                "name": "AMD Radeon(TM) Graphics",
                "vendor": "amd"
              }
            ],
            "adapters_seen": [
              {
                "adapter_key": "pci:0000:01:00.0",
                "confirmed_active": true,
                "engines": [
                  {
                    "avg_percent": 28.402088880408016,
                    "counts_for_attribution": true,
                    "engine_type": "3d",
                    "peak_percent": 30.199127434893853,
                    "ticks_active": 20
                  },
                  {
                    "avg_percent": 0.010812813962950795,
                    "counts_for_attribution": false,
                    "engine_type": "copy",
                    "peak_percent": 0.01252688832094108,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "jpeg_decode_3",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "ofa_0",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "security",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "security_1",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "videodecode",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "videoencode",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "vr",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  }
                ],
                "luid": "0x0000000000014074",
                "max_consecutive_active_ticks": 20,
                "name": "NVIDIA GeForce RTX 5090",
                "selected": true,
                "ticks_active": 20,
                "vendor": "nvidia",
                "vendor_id": 4318
              }
            ],
            "evaluated_at_ns": 20233183700,
            "final": true,
            "min_consecutive_active_ticks": 3,
            "reason": "the process used 3D or compute only on the selected NVIDIA adapter",
            "reevaluate_every_ticks": 10,
            "selected_adapter_key": "pci:0000:01:00.0",
            "selected_luid": "0x0000000000014074",
            "status": "verified",
            "ticks_observed": 21
          },
          "status": "verified"
        },
        "domain": "app_frame",
        "frames": 1209,
        "swapchainKey": "0x2953e9fb830"
      },
      {
        "attribution": {
          "evidence": {
            "adapters_known": [
              {
                "adapter_key": "pci:0000:01:00.0",
                "luid": "0x0000000000014074",
                "name": "NVIDIA GeForce RTX 5090",
                "vendor": "nvidia"
              },
              {
                "adapter_key": "pci:0000:79:00.0",
                "luid": "0x0000000000017389",
                "name": "AMD Radeon(TM) Graphics",
                "vendor": "amd"
              }
            ],
            "adapters_seen": [
              {
                "adapter_key": "pci:0000:01:00.0",
                "confirmed_active": true,
                "engines": [
                  {
                    "avg_percent": 28.402088880408016,
                    "counts_for_attribution": true,
                    "engine_type": "3d",
                    "peak_percent": 30.199127434893853,
                    "ticks_active": 20
                  },
                  {
                    "avg_percent": 0.010812813962950795,
                    "counts_for_attribution": false,
                    "engine_type": "copy",
                    "peak_percent": 0.01252688832094108,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "jpeg_decode_3",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "ofa_0",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "security",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "security_1",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "videodecode",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "videoencode",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "vr",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  }
                ],
                "luid": "0x0000000000014074",
                "max_consecutive_active_ticks": 20,
                "name": "NVIDIA GeForce RTX 5090",
                "selected": true,
                "ticks_active": 20,
                "vendor": "nvidia",
                "vendor_id": 4318
              }
            ],
            "evaluated_at_ns": 20233183700,
            "final": true,
            "min_consecutive_active_ticks": 3,
            "reason": "the process used 3D or compute only on the selected NVIDIA adapter",
            "reevaluate_every_ticks": 10,
            "selected_adapter_key": "pci:0000:01:00.0",
            "selected_luid": "0x0000000000014074",
            "status": "verified",
            "ticks_observed": 21
          },
          "status": "verified"
        },
        "domain": "app_present",
        "frames": 1209,
        "swapchainKey": "0x2953e9fb830"
      },
      {
        "attribution": {
          "evidence": {
            "adapters_known": [
              {
                "adapter_key": "pci:0000:01:00.0",
                "luid": "0x0000000000014074",
                "name": "NVIDIA GeForce RTX 5090",
                "vendor": "nvidia"
              },
              {
                "adapter_key": "pci:0000:79:00.0",
                "luid": "0x0000000000017389",
                "name": "AMD Radeon(TM) Graphics",
                "vendor": "amd"
              }
            ],
            "adapters_seen": [
              {
                "adapter_key": "pci:0000:01:00.0",
                "confirmed_active": true,
                "engines": [
                  {
                    "avg_percent": 28.402088880408016,
                    "counts_for_attribution": true,
                    "engine_type": "3d",
                    "peak_percent": 30.199127434893853,
                    "ticks_active": 20
                  },
                  {
                    "avg_percent": 0.010812813962950795,
                    "counts_for_attribution": false,
                    "engine_type": "copy",
                    "peak_percent": 0.01252688832094108,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "jpeg_decode_3",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "ofa_0",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "security",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "security_1",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "videodecode",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "videoencode",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  },
                  {
                    "avg_percent": 0.0,
                    "counts_for_attribution": false,
                    "engine_type": "vr",
                    "peak_percent": 0.0,
                    "ticks_active": 0
                  }
                ],
                "luid": "0x0000000000014074",
                "max_consecutive_active_ticks": 20,
                "name": "NVIDIA GeForce RTX 5090",
                "selected": true,
                "ticks_active": 20,
                "vendor": "nvidia",
                "vendor_id": 4318
              }
            ],
            "evaluated_at_ns": 20233183700,
            "final": true,
            "min_consecutive_active_ticks": 3,
            "reason": "the process used 3D or compute only on the selected NVIDIA adapter",
            "reevaluate_every_ticks": 10,
            "selected_adapter_key": "pci:0000:01:00.0",
            "selected_luid": "0x0000000000014074",
            "status": "verified",
            "ticks_observed": 21
          },
          "status": "verified"
        },
        "domain": "displayed",
        "frames": 1209,
        "swapchainKey": "0x2953e9fb830"
      }
    ]
  },
  "ok": true,
  "schema": "ludoris.cli/1.0"
}

No Ludoris-* ETW session is left.
```

## Next

Sign out and back in so the Performance Log Users membership applies, then run the non-elevated real suites: `powershell -File tools\test.ps1 -Preset x64-debug -Suite real`.
