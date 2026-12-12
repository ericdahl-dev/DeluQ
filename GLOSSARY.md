# Glossary

Terms for the Deluge port's host layer (`deluge/tests/unit/{firmware,instruments,parameters,render_spike,headless}`).
The firmware under `deluge/src` is upstream code and keeps its own names.

**Host layer**
Everything the port gives the firmware in place of the Deluge's hardware and start-up, so the firmware's own sources
run on a Linux host unchanged. Lives in `deluge/tests/unit/firmware` and is linked into each test executable.
_Avoid_: harness (that's the whole repo), shim, mocks.

**Stand-in**
A function or variable the host layer defines in place of firmware that isn't built, with the firmware's own
signature, type and value. An `unbuilt_*.cpp` stand-in fails the test that reaches it (`unbuilt.h`); a `host_*.cpp`
stand-in answers as the hardware does with nothing connected (or, for the codec and card, does the job on the host).
_Avoid_: stub, fake, mock (the parameter tests' allocator is the only mock).

**Host profile**
The set of stand-ins and extra firmware one kind of test executable runs on, chosen at link time: each executable
links exactly one. Three exist: instrument (InstrumentTests, ParameterTests: no audio engine, no scheduler, the
tests' display), engine (RenderSpike: the firmware's audio engine through ALSA) and headless (HeadlessTests: the
firmware's start-up, scheduler and audio engine). A build flag turns executables on; it never changes a profile.
_Avoid_: build mode, configuration, "the main-loop build" (a build folder holds every profile).

**Common host library**
The part of the host layer every profile shares (`HostCommon`): the drivers', DSP and allocator stand-ins, the host
services and the version. A stand-in goes here only if every profile answers the same.
_Avoid_: FirmwareHost (the old single library, one profile per build folder).
