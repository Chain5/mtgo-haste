using System.IO;
using Google.FlatBuffers;
using Haste.Agent;
using Haste.Protocol;

// Writes the frames that tests/core/core_tests.cpp expects in readsFramesWrittenByCSharp.
using FileStream output = File.Create(args[0]);

ProtocolWriter.WriteHello(output, "3.4.1");

WriteLife(sequence: 7, isSnapshot: true, life: 20);
WriteLife(sequence: 8, isSnapshot: false, life: 17);

void WriteLife(ulong sequence, bool isSnapshot, int life)
{
    FlatBufferBuilder builder = new(256);
    Offset<Player> player = Player.CreatePlayer(builder, seat: 1, nameOffset: builder.CreateString("Zoë"), life: life);
    VectorOffset players = Update.CreatePlayersVector(builder, [player]);
    Offset<Update> update = Update.CreateUpdate(builder, sequence, isSnapshot, playersOffset: players);
    ProtocolWriter.WriteFrame(output, builder, Message.Update, update.Value);
}
