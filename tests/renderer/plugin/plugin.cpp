// A library the test renderer loads on request (--load-dll), so tests have a library load with a known time and name.
extern "C" __declspec(dllexport) int ludorisTestPluginValue() { return 42; }
