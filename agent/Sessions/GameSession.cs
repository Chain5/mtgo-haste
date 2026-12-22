using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Windows;
using System.Windows.Threading;
using Haste.Agent.Actions;
using Haste.Agent.Images;
using Haste.Agent.Pipe;
using Haste.Agent.Reading;
using Haste.Protocol;
using WotC.MtGO.Client.Common.ServiceLocation;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;
using WotC.MtGO.Client.Model.Play.Tournaments;
using WotC.MtGO.Client.Model.Settings;

namespace Haste.Agent.Sessions;

/// <summary>
/// Follows one game: sends every change to the client and records it in %LOCALAPPDATA%\Haste\recordings. MTGO raises
/// game events on its UI thread, and everything in this class runs on that thread.
/// </summary>
internal sealed class GameSession(IGame _game)
{
    // ponytail: the client shows one game at a time, the first one still in progress. Add a game picker if someone plays
    // two at once.
    private static GameSession? _current;

    private readonly GameCapture _gameCapture = new(_game);
    private readonly GameReader _gameReader = new(_game, Stops());
    private readonly Stopwatch _clock = new();
    private StreamWriter? _captureWriter;
    private FileStream? _frameWriter;
    private bool _isClosed;
    private bool _isReadPending;
    private long _lastFlushMs;
    private bool _isCaptureOn;

    /// <summary>Sends the current game to a client that has just connected.</summary>
    public static void SendSnapshot()
    {
        if (_current is not null)
            PipeServer.Send(ProtocolWriter.ToFrame(_current._gameReader.LastSnapshot()));
    }

    /// <summary>Runs a command from the client. Called on the UI thread.</summary>
    public static void RunCommand(CommandT command)
    {
        if (command.Kind == CommandKind.Sideboard)
        {
            SideboardSession.RunCommand(command);
            return;
        }

        string? refusal = _current is null || _current._isClosed ? "There is no game" : _current.Run(command);
        if (refusal is not null)
            PipeServer.Send(ProtocolWriter.ToFrame(new CommandRefusedT { Reason = refusal }));
    }

    public void Start()
    {
        _game.GameChanged += (_, _) => OnEvent(nameof(_game.GameChanged));
        _game.GameStateChanged += (_, _) => OnEvent(nameof(_game.GameStateChanged));
        _game.PromptChanged += (_, _) => OnEvent(nameof(_game.PromptChanged));
        _game.ActivePlayerChanged += (_, _) => OnEvent(nameof(_game.ActivePlayerChanged));
        _game.PriorityPlayerChanged += (_, _) => OnEvent(nameof(_game.PriorityPlayerChanged));
        _game.CurrentPhaseChanged += (_, _) => OnEvent(nameof(_game.CurrentPhaseChanged));
        _game.CurrentTurnChanged += (_, _) => OnEvent(nameof(_game.CurrentTurnChanged));
        _game.ChessClockRunningPlayerChanged += (_, _) => OnEvent(nameof(_game.ChessClockRunningPlayerChanged));
        _game.CurrentAnimationChanged += (_, _) => OnEvent(nameof(_game.CurrentAnimationChanged));
        _game.PlayersReordered += (_, _) => OnEvent(nameof(_game.PlayersReordered));
        _game.IsSpecialStepChanged += (_, _) => OnEvent(nameof(_game.IsSpecialStepChanged));
        _game.ChatReceived += (_, _) => OnEvent(nameof(_game.ChatReceived));
        _game.NewUserChatReceived += (_, _) => OnEvent(nameof(_game.NewUserChatReceived));
        _game.PropertyChanged += (_, changed) =>
        {
            if (changed.PropertyName?.EndsWith("Preferences") == true)
                OnEvent(changed.PropertyName);
        };
        _game.GamePlayerYields?.ValueChanged += (_, _) => OnEvent(nameof(_game.GamePlayerYields));
        _game.GameActionPerformed += (_, _) => OnEvent(nameof(_game.GameActionPerformed));
        // The match ends after its last game does, so follow match status too.
        _game.Match?.MatchStatusChanged += (_, _) => OnEvent("MatchStatusChanged");
        OnEvent("Started");
    }

    // Stops are a user setting, shared by every game.
    private static IGamePlayerStopsCollection? Stops() =>
        ObjectProvider.Get<ISettings>().GetSetting(SettingName.GamePlayStops1v1) as IGamePlayerStopsCollection;

    private string? Run(CommandT command)
    {
        ReadChanges(); // Apply anything that just arrived from the server first.
        if (_isClosed)
            return "The game is over";

        string? refusal;
        if (command.Kind != CommandKind.Action)
            refusal = GameMenu.Run(_game, Stops(), command);
        else if (command.Sequence < _gameReader.TableSequence) // Stale: an OK meant for one spell would let the next one resolve.
            refusal = "The game has changed: look again";
        else
            refusal = CommandRunner.Run(_game, command);
        WriteLine(new()
        {
            ["command"] = command.ActionId,
            ["kind"] = command.Kind.ToString(),
            ["menu"] = command.Menu.ToString(),
            ["phase"] = command.Phase.ToString(),
            ["pass"] = command.Pass.ToString(),
            ["holdsPriority"] = command.HoldsPriority,
            ["ms"] = _clock.ElapsedMilliseconds,
            ["sequence"] = command.Sequence,
            ["card"] = command.CardId,
            ["choice"] = command.Choice,
            ["modes"] = command.Modes?.Select(mode => (int)mode).ToList(),
            ["targets"] = command.Targets?.Select(targetChoice => targetChoice.TargetIds).ToList(),
            ["refusal"] = refusal,
        });
        OnEvent("Command");
        return refusal;
    }

    private void OnEvent(string eventName) => AgentLog.Guard(() =>
    {
        if (!IsFollowing())
            return;

        WriteLine(new() { ["event"] = eventName, ["ms"] = _clock.ElapsedMilliseconds });

        // Read once per burst of events, after MTGO has finished applying them.
        if (!_isReadPending)
        {
            _isReadPending = true;
            Application.Current.Dispatcher.BeginInvoke(new System.Action(() => AgentLog.Guard(ReadChanges)));
        }
    });

    // MTGO lists the games of every open match, and the players are known only after a few events, so each event checks
    // again.
    private bool IsFollowing()
    {
        if (_captureWriter is null && !_isClosed && (_game.IsReplay || GameCapture.FindLocalPlayer(_game) is not null))
        {
            string folder = Path.Combine(AgentLog.Folder, "recordings");
            Directory.CreateDirectory(folder);
            string path = Path.Combine(folder, $"{DateTime.Now:yyyyMMdd-HHmmss}-game{_game.Id}");
            _frameWriter = File.Create(path + ".frames");
            _captureWriter = new StreamWriter(path + ".jsonl");
            _isCaptureOn = File.Exists(Path.Combine(AgentLog.Folder, "capture.on"));
            _clock.Start();
            AgentLog.Write($"Following {path}");
            // Launch the client only for a live game the player is in (MTGO also lists other people's open matches):
            // not for a replay or a game that is already over.
            if (!_game.IsReplay && _game.GameState != WotC.MtGO.Client.Model.Play.GameState.Finished)
            {
                AgentLog.Guard(ClientLauncher.StartIfMissing); // Separate guard: a bad Godot path must not stop the rest.
            }
        }
        return _captureWriter is not null;
    }

    private void ReadChanges()
    {
        _isReadPending = false;
        if (_captureWriter is null)
            return;

        // Update the client first, since it is the one waiting.
        var readClock = Stopwatch.StartNew();
        UpdateT? update = _gameReader.ReadUpdate();
        double readMs = readClock.Elapsed.TotalMilliseconds;
        if (update is not null)
            Publish(update);

        if (_isCaptureOn)
        {
            AgentLog.Guard(() =>
            {
                foreach (string change in _gameCapture.ReadChanges())
                    _captureWriter.WriteLine(change);
            });
        }

        WriteLine(new() { ["read"] = update?.Sequence, ["ms"] = _clock.ElapsedMilliseconds, ["costMs"] = readMs });

        // Once a second at most: if MTGO crashes, the recording loses at most its last second.
        if (_clock.ElapsedMilliseconds - _lastFlushMs >= 1000)
        {
            _lastFlushMs = _clock.ElapsedMilliseconds;
            AgentLog.Guard(() =>
            {
                _captureWriter.Flush();
                _frameWriter!.Flush();
            });
        }
    }

    // A finished game stays open, because its prompt still offers to draw a card or reveal the hand. The next game closes it.
    private bool IsOver => _game.GameState == WotC.MtGO.Client.Model.Play.GameState.Finished;

    private void Publish(UpdateT update)
    {
        update.ElapsedMs = (uint)_clock.ElapsedMilliseconds;
        byte[] frame = ProtocolWriter.ToFrame(update);
        AgentLog.Guard(() =>
        {
            _frameWriter!.Write(frame, 0, frame.Length);
        });

        if (_current is null || _current._isClosed || (_current != this && _current.IsOver && !IsOver))
        {
            if (_current != this)
                _current?.Close();
            _current = this;
            SendSnapshot(); // The update may not be this game's first; the snapshot already includes it.
            AgentLog.Guard(RequestDeckImages);
        }
        else if (_current == this)
        {
            PipeServer.Send(frame);
        }

        if (_current == this)
        {
            update.Cards.Select(card => card.CatalogId)
                .Concat(update.Game?.Prompt?.Options.SelectMany(option => option.ChoiceCatalogIds) ?? [])
                .ToList().ForEach(catalogId => AgentLog.Guard(() => CardImages.Request(catalogId)));
            update.Cards.Where(card => card.PictureId != 0).ToList().ForEach(card => AgentLog.Guard(
                () => CardImages.Request(card.PictureId, card.CatalogId, _gameReader.PictureTexts[card.PictureId])));
            foreach (IGamePlayer gamePlayer in _game.Players)
            {
                AgentLog.Guard(() => CardImages.RequestAvatar(gamePlayer.User?.CurrentAvatar));
            }
        }
    }

    // Rendering a card image takes a moment; doing it now means the image is ready when the player draws the card.
    private void RequestDeckImages()
    {
        IDeck? deck = _game.Match is ILeagueMatch leagueMatch
            ? leagueMatch.ParentEvent.LocalUserInLeague?.ActiveDeck
            : _game.Match?.DeckUsedToJoin;
        List<int> catalogIds = deck?.ItemIds.ToList() ?? [];
        AgentLog.Write($"Cards in the deck: {catalogIds.Count}");
        catalogIds.ForEach(catalogId => AgentLog.Guard(() => CardImages.Request(catalogId)));
    }

    // The recording is for developers, the game is for the player: a recording failure must not affect the game.
    private void WriteLine(Dictionary<string, object?> line) => AgentLog.Guard(() => _captureWriter!.WriteLine(JsonText.Of(line)));

    private void Close()
    {
        _isClosed = true;
        _captureWriter?.Dispose();
        _captureWriter = null;
        _frameWriter?.Dispose();
        _frameWriter = null;
    }
}
