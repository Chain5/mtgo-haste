using System;
using System.Linq;
using System.Windows;
using Haste.Protocol;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent;

/// <summary>Tells the client when the player can change their deck between two games, and takes the new deck.</summary>
internal sealed class SideboardSession(IMatch _match)
{
    private static SideboardSession? _current;

    private bool _hasAskedForDeck;

    /// <summary>For a client that has just connected.</summary>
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

    // MTGO tells it in the middle of a change: the match is read after it.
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
        // As MTGO's own window does, for a deck it does not have or has only in part.
        if (!_hasAskedForDeck && sideboarding.Cards.Sum(card => card.MainCount) < Math.Max(1, sideboarding.MinimumMain))
        {
            _hasAskedForDeck = true; // It comes with DeckForSideboardingChanged.
            MtgoPlay.RequestDeck(_match);
        }
        sideboarding.Cards.ForEach(card => AgentLog.Guard(() => CardImages.Request(card.CatalogId)));
        PipeServer.Send(ProtocolWriter.ToFrame(sideboarding));
    }
}
