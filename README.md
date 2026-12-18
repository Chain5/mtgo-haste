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
| `client/core/` | Frame reader and writer, game state, table layout, the choices of the player, replay. Pure C++, no Godot and no Win32 |
| `client/godot/` | Godot extension and project |
| `client/injector/` | `haste-inject.exe [pid]`, finds MTGO and puts the bootstrap into it |
| `client/pipe/` | Reads and writes the agent's pipe (Windows only) |
| `protocol/` | `haste.fbs`, the only definition of the messages, and the code generated from it |
| `tests/` | Core tests, and C# frames read back by C++ |

## Build (Linux)

Needs cmake, ninja, g++ and the .NET 10 SDK. For the Windows build, also mingw-w64
(`sudo apt install g++-mingw-w64-x86-64`) or Docker; with Wine installed, that build also tests the bootstrap and the pipe.
The first build compiles godot-cpp and takes a few minutes; `-DHASTE_BUILD_GODOT=OFF` skips it.

```bash
cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug
./scripts/build-windows.sh       # bootstrap, injector, agent and client in build/dist
./scripts/generate-protocol.sh   # after editing protocol/haste.fbs
```

To see the client on Linux, play a recorded game in it, with Godot 4.5 or later. `--cards` is a copy of the card images
of a Windows machine (see below); without them the cards are drawn as text.

```bash
godot --path client/godot/project -- --replay=/absolute/path/to/a/game.frames --cards=/absolute/path/to/cards
```

## Try it on Windows

Copy `build/dist` to the Windows machine, start MTGO, then run `haste-inject.exe`: it finds MTGO by itself. With more
than one MTGO open it lists their process ids: pass one, `haste-inject.exe <process id>`. It prints `Agent started`, or the
step that failed. The agent logs to `%LOCALAPPDATA%\Haste\agent.log`.

Then start the client with the Godot executable for Windows (the standard version, not .NET): `Godot.exe --path client`.
It connects by itself, before or after the agent starts.

Click a card to use it, or drag it from the hand to the battlefield, then click its targets; a click on a target again removes it, or adds one when dividing damage. Space
presses the highlighted button, Esc or the right button cancels. **The clicks are real moves in MTGO.** A question the
client does not know it leaves to MTGO's own window, and says so.

A long list (creature types, card names) opens with a box to search in it, with what is in the game first; a large number is
written. To put cards in order, click them from the first to the last. A mode that can be chosen more than once takes one
more at each click, and asks for its targets each time. To always yield to an ability, click it on the stack.

A card is outlined when it can be played now and its mana can be paid. MTGO does not say the second thing: the client works it
out, and when a card may cost less than is written (affinity, a cost reducer on the battlefield) it outlines it anyway.

Combat damage starts divided as MTGO proposes: the arrows on each blocker, or on the player, take one point off or add one.
OK comes back when all of it is assigned. Click a graveyard or an exile to see all its cards and use them; the wheel
scrolls, Esc or a click outside closes.

Between two games of a match the client shows the deck: a click moves a copy between the main deck and the sideboard, Shift +
click all of them, and "Submit the deck" sends it. In a limited event, basic lands can be added only in MTGO's window.

The client opens in full screen; F11 leaves it. The keys are MTGO's: F1 lists them. Right click (hold) on a card to see it big;
on the table it opens MTGO's menu (undo, concede, yields). In the bar between the two battlefields, a click on a step turns
its stop on or off, above for the opponent's turn and below for yours; the right button passes until there. Enter writes in
the chat. Not there yet: a game with more than two players.

The agent lets MTGO draw each card once, into `%LOCALAPPDATA%\Haste\cards`: 
the player's deck when the game starts, the others when they are first seen; until then the
client draws it as text. A card with no printed text, as most tokens, is drawn again with the text it has in the game. The folder is emptied when MTGO is updated. The
images are Wizards' art: never commit or distribute them. The mana symbols are there too, in
`symbols`.

Every game you play and every replay opened after that is written to `%LOCALAPPDATA%\Haste\recordings`: the `.frames`
file is what the client received, to replay it; the `.jsonl` file has more detail, to study MTGO. It also has every
command the client sent, and why one was refused.
Cards the player cannot see are recorded without their name. Both files contain the names of the players. The `.frames` file also has the log of the game and the chat.
