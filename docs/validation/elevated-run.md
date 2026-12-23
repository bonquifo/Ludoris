# Elevated run

- Started: 2026-12-23 01:26:40 UTC
- Script: tools/elevated-setup.ps1, preset x64-debug, elevated terminal opened by the user
- User names, machine name and profile paths are redacted.

## Results

- capture_real ctest exit code: 0
- elevated capture exit code: 0
- leftover ETW sessions: none

## Log

```text

== capture_real tests (elevated token) ==
      Start 594: PresentMonRealTest.ProbeNeverStartsAnything
14/25 Test #594: PresentMonRealTest.ProbeNeverStartsAnything .........................................   Passed    0.08 sec
      Start 595: PresentMonRightsTest.GracefulStopLatencyAndCleanEtw
15/25 Test #595: PresentMonRightsTest.GracefulStopLatencyAndCleanEtw .................................   Passed    3.17 sec
      Start 596: PresentMonRightsTest.ForcedStopFallbackLeavesNoSession
16/25 Test #596: PresentMonRightsTest.ForcedStopFallbackLeavesNoSession ..............................   Passed    0.15 sec
      Start 597: PresentMonRightsTest.ExplicitForcedStopTerminatesTheHelperAndStopsTheNamedSession
17/25 Test #597: PresentMonRightsTest.ExplicitForcedStopTerminatesTheHelperAndStopsTheNamedSession ...   Passed    0.14 sec
      Start 598: PresentMonRightsTest.KillingTheOwnedPresentMonIsAProviderFailure
18/25 Test #598: PresentMonRightsTest.KillingTheOwnedPresentMonIsAProviderFailure ....................   Passed    0.18 sec
      Start 599: PresentMonRightsTest.RestrictedTokenWithoutTheTracingGroupsIsRightsDenied
19/25 Test #599: PresentMonRightsTest.RestrictedTokenWithoutTheTracingGroupsIsRightsDenied ...........***Skipped   0.07 sec
      Start 600: SensorSamplerRealTest.SamplesThisTestProcessForFiveSecondsAtOneHertz
20/25 Test #600: SensorSamplerRealTest.SamplesThisTestProcessForFiveSecondsAtOneHertz ................   Passed    5.39 sec
      Start 601: SensorSamplerRealTest.SteadyStateOverheadStaysBelowHalfAPercentOfOneCore
21/25 Test #601: SensorSamplerRealTest.SteadyStateOverheadStaysBelowHalfAPercentOfOneCore ............   Passed   26.12 sec
      Start 602: SensorSamplerRealTest.PcieThroughputIsOptInAndReadAtMostOncePerConfiguredInterval
22/25 Test #602: SensorSamplerRealTest.PcieThroughputIsOptInAndReadAtMostOncePerConfiguredInterval ...   Passed    3.31 sec
      Start 603: SensorSamplerRealTest.ProcessExitTurnsProcessReadingsIntoLostSamples
23/25 Test #603: SensorSamplerRealTest.ProcessExitTurnsProcessReadingsIntoLostSamples ................   Passed    3.61 sec
      Start 604: SensorSamplerRealTest.RendererOnTheRtx5090IsAttributedAndShowsEngineActivity
24/25 Test #604: SensorSamplerRealTest.RendererOnTheRtx5090IsAttributedAndShowsEngineActivity ........   Passed   12.32 sec
      Start 605: SensorSamplerRealTest.RendererOnTheIntegratedGpuIsNotNvidiaAndLeavesTheRtxIdle
25/25 Test #605: SensorSamplerRealTest.RendererOnTheIntegratedGpuIsNotNvidiaAndLeavesTheRtxIdle ......   Passed   14.79 sec

100% tests passed out of 25

Label Time Summary:
capture_real    =  99.40 sec*proc (25 tests)

Total Test time (real) = 100.31 sec

The following tests did not run:
	582 - EtwNoRightsRealTest.TierUIsDeniedVerbatimWithNoSessionLeftBehind (Skipped)
	583 - EtwNoRightsRealTest.ANonElevatedKernelTierAttemptIsDeniedAndNotRetried (Skipped)
	584 - EtwNoRightsRealTest.DestroyingAProviderThatNeverStartedLeavesNothing (Skipped)
	585 - EtwNoRightsRealTest.TheDisclosureIsStillRequired (Skipped)
	588 - EtwRightsRealTest.ANonElevatedKernelTierIsDeniedWhileTierUKeepsWorking (Skipped)
	599 - PresentMonRightsTest.RestrictedTokenWithoutTheTracingGroupsIsRightsDenied (Skipped)


== elevated baseline + detailed capture of the test renderer ==
game added: 2c430dc1-a206-41ef-a58b-0cd5199ff7e7
capture exit code: 0
{
  "command": "capture start",
  "data": {
    "adapterAttribution": "verified",
    "cleanup": {
      "finalize": {
        "events": 3,
        "frames": 3669,
        "rawRetained": false,
        "sensorSamples": 17800,
        "stagingRemoved": true,
        "streams": 3
      },
      "forcedProviderStop": false,
      "framesAccepted": 3669,
      "framesQueueDropped": 0,
      "providers": {
        "detailed_etw": {
          "detail": {
            "aggregator": {
              "binForcedFinalizations": 0,
              "cpuSamples": 622,
              "cpuStateMismatches": 0,
              "eventsAccepted": 15099,
              "eventsDroppedNotTarget": 6834390,
              "eventsLate": 1119,
              "eventsSeen": 6849489,
              "ioFromKernel": {
                "diskReadBytes": 0,
                "diskWriteBytes": 0,
                "fileBytes": 58911,
                "fileOps": 24
              },
              "ioFromManifest": {
                "diskReadBytes": 0,
                "diskWriteBytes": 0,
                "fileBytes": 58911,
                "fileOps": 24
              },
              "outOfOrderClamped": 1,
              "rowsDropped": 0,
              "rowsProduced": 17029,
              "threadCapDrops": 0
            },
            "buffersLost": 0,
            "cleanup": {
              "join": {},
              "leftover_sessions": [],
              "reason": "stop"
            },
            "decoders": {
              "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                "cachedSchemas": 7,
                "decoded": 1626750,
                "ignored": 324,
                "schemaErrors": 0,
                "schemaProblems": [],
                "truncated": 0
              },
              "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                "cachedSchemas": 14,
                "decoded": 5222739,
                "ignored": 2159667,
                "schemaErrors": 1,
                "schemaProblems": [
                  "Thread CSwitch v5: TdhGetEventInformation returned 1168"
                ],
                "truncated": 0
              }
            },
            "eventsProcessed": 9009480,
            "lostEvents": 0,
            "realTimeBuffersLost": 0,
            "rowsDroppedByBudget": 0,
            "rowsSent": 17029,
            "sessions": {
              "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                "buffersLost": 0,
                "buffersWritten": 3538,
                "lostEvents": 0,
                "processTraceResult": 0,
                "realTimeBuffersLost": 0,
                "records": 1627074,
                "statsQueried": true,
                "stopWin32": 0
              },
              "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                "buffersLost": 0,
                "buffersWritten": 3383,
                "lostEvents": 0,
                "processTraceResult": 0,
                "realTimeBuffersLost": 0,
                "records": 7382406,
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
                    "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c (EVENT_TRACE_SYSTEM_LOGGER_MODE)",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "note": "CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS",
                    "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                    "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
                    "text": "",
                    "win32": 0
                  },
                  {
                    "stage": "OpenTraceW",
                    "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                    "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                    "target": "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                    "target": "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
            "etwSession": "Ludoris-PM-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
            "stats": {
              "etw_session_name": "Ludoris-PM-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
              "exit_code": 0,
              "forced_stop": false,
              "ingest": {
                "bytes_read": 345276,
                "discarded_tail_records": 0,
                "dropped_presents": 0,
                "duplicate_rows_dropped": 0,
                "foreign_process_rows": 0,
                "frames_app_frame": 1223,
                "frames_app_present": 1223,
                "frames_displayed": 1223,
                "invalid_durations": 0,
                "layout": "default",
                "na_counts": {
                  "between_simulation_start": 1223
                },
                "oversized_records": 0,
                "parse_errors": 0,
                "presents_seen": 1223,
                "qpc_regressions": 0,
                "rows_read": 1223,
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
              "shutdown_latency_ms": 114,
              "start_confirmed_by_etw": true,
              "state": "stopped",
              "stderr_tail": ""
            },
            "stop": {
              "etwSessionLeftOver": false,
              "kind": "graceful",
              "note": "",
              "processExitLatencyMs": 114,
              "shutdownLatencyMs": 114
            },
            "streams": {
              "recommendation": {
                "candidates": [],
                "reason": "the busiest stream by sustained presents",
                "status": "recommended",
                "stream": "58040:0x22c6a9fea00"
              },
              "selected": null,
              "streams": [
                {
                  "dropped_presents": 0,
                  "first_qpc": 106986222315,
                  "key": "58040:0x22c6a9fea00",
                  "last_qpc": 107189891064,
                  "pid": 58040,
                  "runtime": "DXGI",
                  "sustained_presents": 600,
                  "swapchain": "0x22c6a9fea00",
                  "total_presents": 1223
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
                        "avg_percent": 28.611930548371056,
                        "counts_for_attribution": true,
                        "engine_type": "3d",
                        "peak_percent": 30.727430436508314,
                        "ticks_active": 20
                      },
                      {
                        "avg_percent": 0.011366233744611058,
                        "counts_for_attribution": false,
                        "engine_type": "copy",
                        "peak_percent": 0.013821403180568854,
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
                "evaluated_at_ns": 20473566800,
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
            "max_sampling_duration_ms": 7.0169,
            "median_sampling_duration_ms": 2.377,
            "missed_ticks": 0,
            "open_ms": 4.0709,
            "p95_sampling_duration_ms": 6.8244,
            "pdh_read_max_ms": 5.2972,
            "pdh_read_median_ms": 0.7968,
            "pdh_wildcard_expansions": 3,
            "running": true,
            "sampler_thread_cpu_percent_of_one_core": 0.2308487302418603,
            "sampler_thread_cpu_seconds": 0.046875,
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
              "pdh_expansions": 3,
              "process_memory_counters": "PROCESS_MEMORY_COUNTERS_EX2 with PROCESS_MEMORY_COUNTERS_EX fallback",
              "volume": "C:"
            },
            "steady_state_cpu_percent_by_cycles": 0.29188486711633066,
            "steady_state_cpu_percent_of_one_core": 0.2309055938083272,
            "steady_state_cpu_seconds": 0.046875,
            "steady_state_cycles": 254792630,
            "ticks": 21
          },
          "forced": false
        }
      },
      "released": [
        "detailed_etw: etw-session:Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
        "detailed_etw: etw-consumer-thread:Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
        "detailed_etw: etw-session:Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
        "detailed_etw: etw-consumer-thread:Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
        "detailed_etw: etw-flusher-thread",
        "sensors: sensor sampler thread joined",
        "sensors: high-resolution waitable timer closed",
        "sensors: stop event closed",
        "sensors: PDH queries and counters closed",
        "presentmon: PresentMon helper process and job released",
        "presentmon: ETW session Ludoris-PM-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c stopped",
        "spool writer thread joined"
      ],
      "sensorsQueueDropped": 0,
      "spoolBytes": 950968
    },
    "completeness": "complete",
    "finalize": {
      "events": 3,
      "frames": 3669,
      "rawRetained": false,
      "sensorSamples": 17800,
      "stagingRemoved": true,
      "streams": 3
    },
    "sessionId": "0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
capture: recording (pid 58040)
capture: stopping (pid 58040)
capture: finalizing (pid 58040)
capture: completed (pid 58040)

-- stored session --
{
  "command": "sessions show",
  "data": {
    "activeDurationNs": 20621865500,
    "adapterKey": "pci:0000:01:00.0",
    "buildId": null,
    "captureProfile": {
      "cleanup": {
        "forcedProviderStop": false,
        "framesAccepted": 3669,
        "framesQueueDropped": 0,
        "providers": {
          "detailed_etw": {
            "detail": {
              "aggregator": {
                "binForcedFinalizations": 0,
                "cpuSamples": 622,
                "cpuStateMismatches": 0,
                "eventsAccepted": 15099,
                "eventsDroppedNotTarget": 6834390,
                "eventsLate": 1119,
                "eventsSeen": 6849489,
                "ioFromKernel": {
                  "diskReadBytes": 0,
                  "diskWriteBytes": 0,
                  "fileBytes": 58911,
                  "fileOps": 24
                },
                "ioFromManifest": {
                  "diskReadBytes": 0,
                  "diskWriteBytes": 0,
                  "fileBytes": 58911,
                  "fileOps": 24
                },
                "outOfOrderClamped": 1,
                "rowsDropped": 0,
                "rowsProduced": 17029,
                "threadCapDrops": 0
              },
              "buffersLost": 0,
              "cleanup": {
                "join": {},
                "leftover_sessions": [],
                "reason": "stop"
              },
              "decoders": {
                "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                  "cachedSchemas": 7,
                  "decoded": 1626750,
                  "ignored": 324,
                  "schemaErrors": 0,
                  "schemaProblems": [],
                  "truncated": 0
                },
                "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                  "cachedSchemas": 14,
                  "decoded": 5222739,
                  "ignored": 2159667,
                  "schemaErrors": 1,
                  "schemaProblems": [
                    "Thread CSwitch v5: TdhGetEventInformation returned 1168"
                  ],
                  "truncated": 0
                }
              },
              "eventsProcessed": 9009480,
              "lostEvents": 0,
              "realTimeBuffersLost": 0,
              "rowsDroppedByBudget": 0,
              "rowsSent": 17029,
              "sessions": {
                "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                  "buffersLost": 0,
                  "buffersWritten": 3538,
                  "lostEvents": 0,
                  "processTraceResult": 0,
                  "realTimeBuffersLost": 0,
                  "records": 1627074,
                  "statsQueried": true,
                  "stopWin32": 0
                },
                "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c": {
                  "buffersLost": 0,
                  "buffersWritten": 3383,
                  "lostEvents": 0,
                  "processTraceResult": 0,
                  "realTimeBuffersLost": 0,
                  "records": 7382406,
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
                      "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c (EVENT_TRACE_SYSTEM_LOGGER_MODE)",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "note": "CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS",
                      "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                      "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
                      "text": "",
                      "win32": 0
                    },
                    {
                      "stage": "OpenTraceW",
                      "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                      "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                      "target": "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                      "target": "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
              "etwSession": "Ludoris-PM-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
              "stats": {
                "etw_session_name": "Ludoris-PM-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
                "exit_code": 0,
                "forced_stop": false,
                "ingest": {
                  "bytes_read": 345276,
                  "discarded_tail_records": 0,
                  "dropped_presents": 0,
                  "duplicate_rows_dropped": 0,
                  "foreign_process_rows": 0,
                  "frames_app_frame": 1223,
                  "frames_app_present": 1223,
                  "frames_displayed": 1223,
                  "invalid_durations": 0,
                  "layout": "default",
                  "na_counts": {
                    "between_simulation_start": 1223
                  },
                  "oversized_records": 0,
                  "parse_errors": 0,
                  "presents_seen": 1223,
                  "qpc_regressions": 0,
                  "rows_read": 1223,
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
                "shutdown_latency_ms": 114,
                "start_confirmed_by_etw": true,
                "state": "stopped",
                "stderr_tail": ""
              },
              "stop": {
                "etwSessionLeftOver": false,
                "kind": "graceful",
                "note": "",
                "processExitLatencyMs": 114,
                "shutdownLatencyMs": 114
              },
              "streams": {
                "recommendation": {
                  "candidates": [],
                  "reason": "the busiest stream by sustained presents",
                  "status": "recommended",
                  "stream": "58040:0x22c6a9fea00"
                },
                "selected": null,
                "streams": [
                  {
                    "dropped_presents": 0,
                    "first_qpc": 106986222315,
                    "key": "58040:0x22c6a9fea00",
                    "last_qpc": 107189891064,
                    "pid": 58040,
                    "runtime": "DXGI",
                    "sustained_presents": 600,
                    "swapchain": "0x22c6a9fea00",
                    "total_presents": 1223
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
                          "avg_percent": 28.611930548371056,
                          "counts_for_attribution": true,
                          "engine_type": "3d",
                          "peak_percent": 30.727430436508314,
                          "ticks_active": 20
                        },
                        {
                          "avg_percent": 0.011366233744611058,
                          "counts_for_attribution": false,
                          "engine_type": "copy",
                          "peak_percent": 0.013821403180568854,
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
                  "evaluated_at_ns": 20473566800,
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
              "max_sampling_duration_ms": 7.0169,
              "median_sampling_duration_ms": 2.377,
              "missed_ticks": 0,
              "open_ms": 4.0709,
              "p95_sampling_duration_ms": 6.8244,
              "pdh_read_max_ms": 5.2972,
              "pdh_read_median_ms": 0.7968,
              "pdh_wildcard_expansions": 3,
              "running": true,
              "sampler_thread_cpu_percent_of_one_core": 0.2308487302418603,
              "sampler_thread_cpu_seconds": 0.046875,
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
                "pdh_expansions": 3,
                "process_memory_counters": "PROCESS_MEMORY_COUNTERS_EX2 with PROCESS_MEMORY_COUNTERS_EX fallback",
                "volume": "C:"
              },
              "steady_state_cpu_percent_by_cycles": 0.29188486711633066,
              "steady_state_cpu_percent_of_one_core": 0.2309055938083272,
              "steady_state_cpu_seconds": 0.046875,
              "steady_state_cycles": 254792630,
              "ticks": 21
            },
            "forced": false
          }
        },
        "released": [
          "detailed_etw: etw-session:Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
          "detailed_etw: etw-consumer-thread:Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
          "detailed_etw: etw-session:Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
          "detailed_etw: etw-consumer-thread:Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
          "detailed_etw: etw-flusher-thread",
          "sensors: sensor sampler thread joined",
          "sensors: high-resolution waitable timer closed",
          "sensors: stop event closed",
          "sensors: PDH queries and counters closed",
          "presentmon: PresentMon helper process and job released",
          "presentmon: ETW session Ludoris-PM-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c stopped",
          "spool writer thread joined"
        ],
        "sensorsQueueDropped": 0,
        "spoolBytes": 950968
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
      "bracket_ticks": 0,
      "origin_qpc_ticks": 106985259544,
      "origin_utc_micros": 1797989303611414,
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
    "endUtc": 1797989324233279,
    "frameRows": 3669,
    "framesDropped": 0,
    "framesLost": null,
    "framesReceived": 3669,
    "gameId": "2c430dc1-a206-41ef-a58b-0cd5199ff7e7",
    "id": "0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c (EVENT_TRACE_SYSTEM_LOGGER_MODE)",
                "text": "",
                "win32": 0
              },
              {
                "note": "CSWITCH|DISPATCHER|THREAD|PROCESS|DISK_IO|DISK_IO_INIT|FILE_IO|FILE_IO_INIT|MEMORY_HARD_FAULTS",
                "stage": "TraceSetInformation(TraceSystemTraceEnableFlagsInfo)",
                "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
                "text": "",
                "win32": 0
              },
              {
                "stage": "OpenTraceW",
                "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                "target": "Ludoris-Kernel-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                "target": "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
                "target": "Ludoris-Detail-0ec9f2b1-c28e-4081-b86a-5a297b0edc5c",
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
    "sensorRows": 17800,
    "snapshotId": "213ec24c-81a1-4b8b-833f-8bcffb74c225",
    "startUtc": 1797989303611414,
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
                    "avg_percent": 28.611930548371056,
                    "counts_for_attribution": true,
                    "engine_type": "3d",
                    "peak_percent": 30.727430436508314,
                    "ticks_active": 20
                  },
                  {
                    "avg_percent": 0.011366233744611058,
                    "counts_for_attribution": false,
                    "engine_type": "copy",
                    "peak_percent": 0.013821403180568854,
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
            "evaluated_at_ns": 20473566800,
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
        "frames": 1223,
        "swapchainKey": "0x22c6a9fea00"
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
                    "avg_percent": 28.611930548371056,
                    "counts_for_attribution": true,
                    "engine_type": "3d",
                    "peak_percent": 30.727430436508314,
                    "ticks_active": 20
                  },
                  {
                    "avg_percent": 0.011366233744611058,
                    "counts_for_attribution": false,
                    "engine_type": "copy",
                    "peak_percent": 0.013821403180568854,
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
            "evaluated_at_ns": 20473566800,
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
        "frames": 1223,
        "swapchainKey": "0x22c6a9fea00"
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
                    "avg_percent": 28.611930548371056,
                    "counts_for_attribution": true,
                    "engine_type": "3d",
                    "peak_percent": 30.727430436508314,
                    "ticks_active": 20
                  },
                  {
                    "avg_percent": 0.011366233744611058,
                    "counts_for_attribution": false,
                    "engine_type": "copy",
                    "peak_percent": 0.013821403180568854,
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
            "evaluated_at_ns": 20473566800,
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
        "frames": 1223,
        "swapchainKey": "0x22c6a9fea00"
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
