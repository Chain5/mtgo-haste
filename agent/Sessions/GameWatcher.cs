using System;
using System.Collections;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Windows;
using WotC.MtGO.Client.Common.ServiceLocation;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent.Sessions;

/// <summary>
/// Finds the games MTGO opens, replays included, and follows each one with a <see cref="GameSession"/>.
/// </summary>
internal static class GameWatcher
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

        // Matches that were already open raise no further events; only this private field lists them.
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
            AgentLog.Write("Open matches not found: only matches created from now on are followed");
        }
        AgentLog.Write("Watching for games");
    }

    private static void WatchMatch(IMatch match)
    {
        if (!IsFirstTime(match))
        {
            return;
        }

        match.CurrentGameChanged += (_, changed) => AgentLog.Guard(() => WatchGame(changed.Game ?? match.CurrentGame));
        WatchGame(match.CurrentGame);
        new SideboardSession(match).Start();
    }

    private static void WatchGame(IGame? game)
    {
        if (game is not null && IsFirstTime(game))
        {
            new GameSession(game).Start();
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
}
