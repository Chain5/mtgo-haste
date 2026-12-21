using System.IO;
using Haste.Agent;
using Haste.Agent.Pipe;
using Haste.Protocol;

// Writes the frames that readsFramesWrittenByCSharp in tests/core/core_tests.cpp expects.
using FileStream output = File.Create(args[0]);

output.Write(ProtocolWriter.ToFrame(new HelloT { ProtocolVersion = (ushort)ProtocolVersion.Current, MtgoVersion = "3.4.1" }));
output.Write(ProtocolWriter.ToFrame(LifeUpdate(sequence: 7, isSnapshot: true, life: 20)));
output.Write(ProtocolWriter.ToFrame(LifeUpdate(sequence: 8, isSnapshot: false, life: 17)));

static UpdateT LifeUpdate(ulong sequence, bool isSnapshot, int life) => new()
{
    Sequence = sequence,
    IsSnapshot = isSnapshot,
    Players = [new PlayerT { Seat = 1, Name = "Zoë", Life = life }],
};
