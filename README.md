# mtgo-haste

An alternative game client for Magic: The Gathering Online. You play in Haste's window; MTGO keeps running in the
background and handles everything that talks to Wizards' servers.

> **Note:** Haste is an unofficial fan project. It is not affiliated with, endorsed or supported by Wizards of the Coast.
> Every click in Haste is a real action in your MTGO game.

## How it works

Haste injects a small agent into the running MTGO process. The agent reads the game state through reflection and sends
it to the client over a named pipe; the client sends back the player's actions, which the agent performs in MTGO.

```
MTGO process:  MTGO  <-- reflection -->  agent (C#)  <-- started by --  bootstrap (C++)
                                           |
                                           |  named pipe __haste: uint32 length + FlatBuffers Envelope
                                           |
Haste process:                           client (C++ core + Godot extension)
```

| Directory | Contents |
|---|---|
| `agent/` | The agent, C# on .NET Framework 4.7.2. Runs inside MTGO. `Sessions/` follows games and sideboarding, `Reading/` turns them into protocol updates, `Actions/` performs the player's commands, `Pipe/` talks to the client, `Images/` renders card pictures |
| `bootstrap/` | Native DLL injected into MTGO. Starts the agent in the CLR that MTGO already runs |
| `client/core/` | Plain C++, no Godot or Win32: `stream/` (frames, replays), `game/` (game state and rules), `interaction/` (player input, prompt text), `layout/` (table layout) |
| `client/godot/` | The Godot project, and the extension in `src/`: `table/` (the game table), `panels/`, `cards/` and `common/` (theme and drawing helpers) |
| `client/injector/` | `haste-inject.exe`, which finds MTGO and injects the bootstrap |
| `client/pipe/` | The client side of the pipe (Windows only) |
| `protocol/` | `haste.fbs`, the message definitions, and the code generated from it |
| `tests/` | Core tests, and a C# → C++ protocol round trip |

## Requirements

- **To build** (on Linux): CMake 3.25+, Ninja, g++ and the .NET 10 SDK.
- **For the Windows build:** mingw-w64 (`sudo apt install g++-mingw-w64-x86-64`) or Docker. With Wine installed, the
  Windows build also runs the bootstrap and pipe tests.
- **To play:** Windows with MTGO installed, and [Godot](https://godotengine.org/) 4.5 or later (the standard build,
  not .NET).

The agent is compiled against MTGO's own assemblies, which are not part of this repository. Copy the DLLs from your MTGO
installation into `external/mtgo/` before building (`.gitignore` keeps them out of git). Without them, `ctest` skips the
agent tests and `build-windows.sh` cannot build the agent.

## Building

```bash
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug

./scripts/build-windows.sh       # bootstrap, injector, agent and client, in build/dist
./scripts/generate-protocol.sh   # after editing protocol/haste.fbs
```

The first build compiles godot-cpp and takes a few minutes. Pass `-DHASTE_BUILD_GODOT=OFF` to skip it.

## Running

1. Build with `./scripts/build-windows.sh` and copy `build/dist` to the Windows machine.
2. Start MTGO.
3. Run `haste-inject.exe`. It finds MTGO and prints `Agent started`, or the step that failed. If more than one MTGO is
   running, it lists their process ids; pass the one you want: `haste-inject.exe <pid>`.
4. Start the client: `Godot.exe --path client`. It connects on its own, before or after the agent starts.

To have the agent start the client whenever one of your games begins, put the full path of the Godot executable on the
first line of `%LOCALAPPDATA%\Haste\godot.txt`.

The agent logs to `%LOCALAPPDATA%\Haste\agent.log`.

### Replays on Linux

You can watch a recorded game without Windows or MTGO:

```bash
godot --path client/godot/project -- --replay=/absolute/path/to/game.frames --cards=/absolute/path/to/cards
```

`--cards` points to a copy of the card images from a Windows machine (see [Local files](#local-files)). Without it,
cards are drawn as text.

## Local files

Everything Haste writes is under `%LOCALAPPDATA%\Haste`:

- **`cards/`:** card images rendered by MTGO. The agent renders your deck when a game starts, and other cards the first
  time they show up; until then the client draws them as text. Cards without printed text, such as most tokens, are
  rendered with their in-game text. The folder is cleared when MTGO updates.
- **`cards/symbols/`:** mana symbols.
- **`recordings/`:** one recording per game played, and per replay opened in MTGO.
  - The `.frames` file is exactly what the client received, so it can be replayed. It also contains the game log and the
    chat.
  - The `.jsonl` file has more detail about MTGO's internals, plus every command the client sent and why any was refused.

**Do not commit or share these files:**

- the card images are Wizards of the Coast's artwork;
- recordings contain the players' names (cards a player could not see are recorded without their names).

## License

Haste is free software, licensed under the [GNU General Public License version 3](LICENSE) (`GPL-3.0-only`), with an
[additional permission](LICENSE-EXCEPTION.txt) that allows it to be combined with Magic: The Gathering Online and its
assemblies, which are not free software.

Magic: The Gathering Online, its assemblies, card images and artwork belong to Wizards of the Coast and are not covered by
this license.
