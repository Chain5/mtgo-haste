using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Threading;
using System.Windows;
using System.Windows.Threading;
using WotC.MtGO.Client.Common.ServiceLocation;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent;

/// <summary>
/// Phase 0 tool: writes the games of the local player, and the replays, to %LOCALAPPDATA%\Haste\recordings. Read-only towards MTGO.
/// </summary>
internal static class GameRecorder
{
    private static readonly ConditionalWeakTable<object, object> Watched = new();

    public static void Start() => Application.Current.Dispatcher.BeginInvoke(new Action(() => AgentLog.Guard(Attach)));

    private static void Attach()
    {
        IPlayerEventManager playerEventManager = ObjectProvider.Get<IPlayerEventManager>();
        playerEventManager.PlayerEventsCreated += (_, created) => AgentLog.Guard(() =>
        {
            foreach (IMatch match in created.Events.OfType<IMatch>())
            {
                WatchMatch(match);
            }
        });
        playerEventManager.ReplayEventCreated += (_, created) => AgentLog.Guard(() => WatchGame(created.Replay));

        // A match that is already open raises no event any more, and only this private field lists it.
        FieldInfo? openMatchesField =
            playerEventManager.GetType().GetField("m_openMatchesByEventId", BindingFlags.Instance | BindingFlags.NonPublic);
        if (openMatchesField?.GetValue(playerEventManager) is IDictionary openMatches)
        {
            foreach (IMatch match in openMatches.Values.OfType<IMatch>())
            {
                WatchMatch(match);
            }
        }
        else
        {
            AgentLog.Write("Open matches not found: only matches created from now on are recorded");
        }
        AgentLog.Write("Recorder ready");
    }

    private static void WatchMatch(IMatch match)
    {
        if (!IsFirstTime(match))
        {
            return;
        }

        match.CurrentGameChanged += (_, changed) => AgentLog.Guard(() => WatchGame(changed.Game ?? match.CurrentGame));
        WatchGame(match.CurrentGame);
    }

    private static void WatchGame(IGame? game)
    {
        if (game is not null && IsFirstTime(game))
        {
            new GameRecording(game).Start();
        }
    }

    private static bool IsFirstTime(object watched)
    {
        bool isFirstTime = false;
        Watched.GetValue(watched, _ =>
        {
            isFirstTime = true;
            return new object();
        });
        return isFirstTime;
    }

    private sealed class GameRecording(IGame _game)
    {
        private readonly object _writeLock = new();
        private readonly GameCapture _gameCapture = new(_game);
        private readonly Stopwatch _clock = Stopwatch.StartNew();
        private StreamWriter? _writer;
        private bool _isClosed;
        private int _isCapturePending;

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
            _game.GameActionPerformed += (_, _) => OnEvent(nameof(_game.GameActionPerformed));
            OnEvent("Started");
        }

        // MTGO lists the games of every open match, and who plays is known only after a few events: each one asks again.
        private bool IsRecording()
        {
            if (_writer is null && !_isClosed && (_game.IsReplay || _gameCapture.LocalPlayer is not null))
            {
                string folder = Path.Combine(AgentLog.Folder, "recordings");
                Directory.CreateDirectory(folder);
                string path = Path.Combine(folder, $"{DateTime.Now:yyyyMMdd-HHmmss}-game{_game.Id}.jsonl");
                _writer = new StreamWriter(path) { AutoFlush = true };
                AgentLog.Write($"Recording {path}");
            }
            return _writer is not null;
        }

        private void OnEvent(string eventName) => AgentLog.Guard(() =>
        {
            if (!IsRecording())
            {
                return;
            }

            Dispatcher dispatcher = Application.Current.Dispatcher;
            Write(JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["event"] = eventName,
                ["ms"] = _clock.ElapsedMilliseconds,
                ["isUiThread"] = dispatcher.CheckAccess(),
            }));

            // One reading for a burst of events, after MTGO has finished applying them.
            if (Interlocked.Exchange(ref _isCapturePending, 1) == 0)
            {
                dispatcher.BeginInvoke(new Action(() => AgentLog.Guard(Capture)));
            }
        });

        private void Capture()
        {
            Interlocked.Exchange(ref _isCapturePending, 0);

            var captureClock = Stopwatch.StartNew();
            List<string> changes = _gameCapture.ReadChanges();
            foreach (string change in changes)
            {
                Write(change);
            }
            Write(JsonSerializer.Serialize(new Dictionary<string, object>
            {
                ["captured"] = changes.Count,
                ["ms"] = _clock.ElapsedMilliseconds,
                ["costMs"] = captureClock.Elapsed.TotalMilliseconds,
            }));

            if (_game.GameState == GameState.Finished)
            {
                Close();
            }
        }

        private void Write(string line)
        {
            lock (_writeLock)
            {
                _writer?.WriteLine(line);
            }
        }

        private void Close()
        {
            lock (_writeLock)
            {
                _writer?.Dispose();
                _writer = null;
                _isClosed = true;
            }
        }
    }
}
