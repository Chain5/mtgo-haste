using System;
using System.IO;
using Google.FlatBuffers;
using Haste.Protocol;

namespace Haste.Agent;

/// <summary>Reads the frames the client sends. They come from outside this process, so nothing in them is trusted.</summary>
public static class CommandReader
{
    public const int MaxFrameSize = 64 * 1024;

    /// <summary>Null when the client has left. Throws <see cref="InvalidDataException"/> on anything but a command.</summary>
    public static CommandT? Read(Stream stream)
    {
        byte[] header = new byte[sizeof(uint)];
        if (!TryFill(stream, header))
            return null;

        uint frameSize = BitConverter.ToUInt32(header, 0);
        if (frameSize is 0 or > MaxFrameSize)
            throw new InvalidDataException($"Invalid frame size {frameSize}");

        byte[] frame = new byte[frameSize];
        if (!TryFill(stream, frame))
            return null;

        ByteBuffer byteBuffer = new(frame);
        // Not Envelope.VerifyEnvelope: it asks for an empty file identifier, which the library itself rejects.
        bool isValid = new Verifier(byteBuffer).VerifyBuffer(null, false, EnvelopeVerify.Verify);
        if (!isValid || Envelope.GetRootAsEnvelope(byteBuffer) is not { MessageType: Message.Command } envelope)
            throw new InvalidDataException("Not a command");
        return envelope.MessageAsCommand().UnPack();
    }

    private static bool TryFill(Stream stream, byte[] buffer)
    {
        int filled = 0;
        while (filled < buffer.Length)
        {
            int readSize = stream.Read(buffer, filled, buffer.Length - filled);
            if (readSize == 0)
                return false;
            filled += readSize;
        }
        return true;
    }
}
