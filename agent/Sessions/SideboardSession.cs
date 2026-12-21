using System;
using System.Linq;
using System.Windows;
using Haste.Agent.Images;
using Haste.Agent.Pipe;
using Haste.Protocol;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent.Sessions;

/// <summary>Tells the client when the player can sideboard between games, and submits the new deck.</summary>
internal sealed class SideboardSession(IMatch _match)
{
    private static SideboardSession? _current;

    private bool _hasAskedForDeck;

    /// <summary>Sends the current state to a client that has just connected.</summary>
    public static void SendCurrent() => _current?.Refresh();

    public static void RunCommand(CommandT command)
    {
        string? refusal = _current is null ? "It is not the time to change the deck" : _current.Submit(command);
        AgentLog.Write($"Deck submitted: {refusal ?? "OK"}");
        if (refusal is not null)
            PipeServer.Send(ProtocolWriter.ToFrame(new CommandRefusedT { Reason = refusal }));
    }

    public void Start()
    {
        _match.MatchStatusChanged += (_, _) => RefreshLater();
        _match.DeckForSideboardingChanged += (_, _) => RefreshLater();
        _match.MatchError += (_, error) => AgentLog.Guard(() =>
        {
            AgentLog.Write($"Match {_match.MatchId}: {error.Exception}");
            if (_current == this)
                PipeServer.Send(ProtocolWriter.ToFrame(new CommandRefusedT { Reason = error.Exception?.Message ?? "MTGO refused the deck" }));
        });
        RefreshLater();
    }

    private string? Submit(CommandT command) => SideboardDeck.Submit(_match, command.MainDeckIds ?? []);

    // MTGO raises these events mid-update, so read the match only after the current dispatcher work completes.
    private void RefreshLater() => Application.Current.Dispatcher.BeginInvoke(new System.Action(() => AgentLog.Guard(Refresh)));

    private void Refresh()
    {
        if (!SideboardDeck.IsOpen(_match))
        {
            _hasAskedForDeck = false;
            if (_current == this)
            {
                _current = null;
                PipeServer.Send(ProtocolWriter.ToFrame(new SideboardingT { Cards = [] }));
            }
            return;
        }

        _current = this;
        SideboardingT sideboarding = SideboardDeck.Read(_match);
        AgentLog.Write($"Sideboarding: {_match.Status}, {sideboarding.Cards.Count} cards, {sideboarding.SecondsLeft} s");
        // Request the deck when MTGO has none or only part of it, as MTGO's own window does.
        if (!_hasAskedForDeck && sideboarding.Cards.Sum(card => card.MainCount) < Math.Max(1, sideboarding.MinimumMain))
        {
            _hasAskedForDeck = true; // The deck arrives with DeckForSideboardingChanged.
            MtgoPlay.RequestDeck(_match);
        }
        sideboarding.Cards.ForEach(card => AgentLog.Guard(() => CardImages.Request(card.CatalogId)));
        PipeServer.Send(ProtocolWriter.ToFrame(sideboarding));
    }
}
