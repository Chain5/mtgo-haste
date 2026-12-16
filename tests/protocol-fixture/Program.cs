using System.IO;
using Google.FlatBuffers;
using Haste.Agent;
using Haste.Protocol;

// Writes the frames that tests/core/core_tests.cpp expects in readsFramesWrittenByCSharp.
using FileStream output = File.Create(args[0]);

ProtocolWriter.WriteHello(output, "3.4.1");

FlatBufferBuilder snapshotBuilder = new(256);
Offset<Player> player = Player.CreatePlayer(snapshotBuilder, 1, snapshotBuilder.CreateString("Zoë"), 20);
VectorOffset players = Snapshot.CreatePlayersVector(snapshotBuilder, [player]);
Offset<Snapshot> snapshot = Snapshot.CreateSnapshot(snapshotBuilder, 7, players);
ProtocolWriter.WriteFrame(output, snapshotBuilder, Message.Snapshot, snapshot.Value);

FlatBufferBuilder deltaBuilder = new(256);
Offset<LifeChanged> lifeChanged = LifeChanged.CreateLifeChanged(deltaBuilder, 1, 17);
Offset<Delta> delta = Delta.CreateDelta(deltaBuilder, 8, Change.LifeChanged, lifeChanged.Value);
ProtocolWriter.WriteFrame(output, deltaBuilder, Message.Delta, delta.Value);
