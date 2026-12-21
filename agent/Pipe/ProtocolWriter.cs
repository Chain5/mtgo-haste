using System;
using Google.FlatBuffers;
using Haste.Protocol;

namespace Haste.Agent.Pipe;

/// <summary>Builds pipe frames: a length prefix followed by one message.</summary>
public static class ProtocolWriter
{
    public static byte[] ToFrame(HelloT hello) => ToFrame(new MessageUnion { Type = Message.Hello, Value = hello });

    public static byte[] ToFrame(UpdateT update) => ToFrame(new MessageUnion { Type = Message.Update, Value = update });

    public static byte[] ToFrame(CommandRefusedT commandRefused) =>
        ToFrame(new MessageUnion { Type = Message.CommandRefused, Value = commandRefused });

    public static byte[] ToFrame(SideboardingT sideboarding) =>
        ToFrame(new MessageUnion { Type = Message.Sideboarding, Value = sideboarding });

    private static byte[] ToFrame(MessageUnion message)
    {
        FlatBufferBuilder builder = new(4096);
        builder.Finish(Envelope.Pack(builder, new EnvelopeT { Message = message }).Value);
        byte[] envelope = builder.SizedByteArray();

        // BitConverter is little-endian on every machine MTGO runs on.
        byte[] frame = new byte[sizeof(uint) + envelope.Length];
        BitConverter.GetBytes((uint)envelope.Length).CopyTo(frame, 0);
        envelope.CopyTo(frame, sizeof(uint));
        return frame;
    }
}
