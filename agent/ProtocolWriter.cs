using System;
using System.IO;
using Google.FlatBuffers;
using Haste.Protocol;

namespace Haste.Agent;

/// <summary>Writes protocol messages to a stream, each as a length-prefixed frame.</summary>
public static class ProtocolWriter
{
    public static void WriteHello(Stream stream, string mtgoVersion)
    {
        FlatBufferBuilder builder = new(256);
        StringOffset mtgoVersionOffset = builder.CreateString(mtgoVersion);
        Offset<Hello> hello = Hello.CreateHello(builder, (ushort)ProtocolVersion.Current, mtgoVersionOffset);
        WriteFrame(stream, builder, Message.Hello, hello.Value);
    }

    public static void WriteFrame(Stream stream, FlatBufferBuilder builder, Message messageType, int messageOffset)
    {
        builder.Finish(Envelope.CreateEnvelope(builder, messageType, messageOffset).Value);
        byte[] message = builder.SizedByteArray();

        // One write per frame. BitConverter is little-endian on every machine MTGO runs on.
        byte[] frame = new byte[sizeof(uint) + message.Length];
        BitConverter.GetBytes((uint)message.Length).CopyTo(frame, 0);
        message.CopyTo(frame, sizeof(uint));
        stream.Write(frame, 0, frame.Length);
    }
}
