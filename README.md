# mtgo-haste

An alternative client for MTGO: the player sees and uses this client, while MTGO runs hidden and does the talking to
the servers.

```
MTGO process:  MTGO  <-- reflection -->  agent (C#)  <-- started by --  bootstrap (C++)
                                           |
                                           |  named pipe __haste: uint32 length + FlatBuffers Envelope
                                           |
Our process:                             client (C++ core + Godot extension)
```

| Folder | What it is |
|---|---|
| `agent/` | C# on .NET Framework 4.7.2, inside MTGO |
| `bootstrap/` | Native DLL injected into MTGO; starts the agent in the CLR MTGO already runs |
| `client/core/` | Frame reader and game state. Pure C++, no Godot and no Win32 |
| `client/godot/` | Godot extension and project |
| `client/injector/` | `haste-inject.exe <pid>`, puts the bootstrap into MTGO |
| `protocol/` | `haste.fbs`, the only definition of the messages, and the code generated from it |
| `tests/` | Core tests, and C# frames read back by C++ |

## Build (Linux)

Needs cmake, ninja, g++ and the .NET 10 SDK. For the Windows build, also mingw-w64
(`sudo apt install g++-mingw-w64-x86-64`) or Docker; with Wine installed, that build also tests the bootstrap.
The first build compiles godot-cpp and takes a few minutes; `-DHASTE_BUILD_GODOT=OFF` skips it.

```bash
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
./scripts/build-windows.sh       # bootstrap, injector and agent in build/dist
./scripts/generate-protocol.sh   # after editing protocol/haste.fbs
```

To see the client, open `client/godot/project` with Godot 4.5 or later after a build.

## Try it on Windows

Copy `build/dist` to the Windows machine, start MTGO, then run `haste-inject.exe <MTGO process id>`. It prints
`Agent started`, or the step that failed. The agent logs to `%LOCALAPPDATA%\Haste\agent.log`.

Every game you play and every replay opened after that is written to `%LOCALAPPDATA%\Haste\recordings`, one JSON object per line: the
MTGO event, then what changed. Nothing is sent to MTGO. Cards the player cannot see are recorded without their name.
The text of the prompts is recorded as it is, and can contain player names.
