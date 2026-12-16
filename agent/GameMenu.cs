using System.Collections.Generic;
using System.Linq;
using Haste.Protocol;
using WotC.MtGO.Client.Model.Chat.ClientActions;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent;

/// <summary>
/// What the player can do at any moment, whatever the prompt: the menu MTGO opens with the right button on the table, the
/// stops on the steps, the chat.
/// </summary>
internal static class GameMenu
{
    private const int MaxChatLength = 500;

    // MTGO knows them by their name too, and has no other language.
    private static readonly Dictionary<string, MenuKind> KindsByName = new()
    {
        ["Undo"] = MenuKind.Undo,
        ["Concede Game"] = MenuKind.Concede,
        ["Turn Off Auto-Yields"] = MenuKind.ClearYields,
        ["Yield Until Next End Step"] = MenuKind.YieldUntilEndStep,
        ["Yield Through This Turn"] = MenuKind.YieldThisTurn,
        ["Stack Abilities Automatically"] = MenuKind.StackAbilities,
        ["No Possible Play: Yield All"] = MenuKind.NoPossiblePlay,
        ["Yield Through Opponent Actions I Control"] = MenuKind.YieldOpponentActions,
    };

    public static List<MenuEntryT> Read(IGame game) => Known(game).Select(entry =>
    {
        bool? isOn = entry.Kind switch
        {
            MenuKind.YieldThisTurn => game.YieldThroughThisTurnPreferences,
            MenuKind.StackAbilities => game.AutoStackPreferences,
            MenuKind.NoPossiblePlay => game.NoBluffYieldPreferences,
            MenuKind.YieldOpponentActions => game.YieldThroughOpponentActionsControlledByPlayerPreferences,
            _ => null,
        };
        return new MenuEntryT { Kind = entry.Kind, Name = entry.Action.Name, IsToggle = isOn is not null, IsOn = isOn ?? false };
    }).ToList();

    // ponytail: for two players. With more, MTGO has a stop for each opponent.
    public static List<StopT> ReadStops(IGame game, IGamePlayerStopsCollection? stops) => (game.GamePlayerYields?.Values ?? [])
        .Select(gamePlayerYield =>
        {
            IGamePlayerStop? gamePlayerStop = stops?.Values.FirstOrDefault(candidate => candidate.Phase == gamePlayerYield.Phase);
            return new StopT
            {
                Phase = GameReader.ToProtocol<Phase>(gamePlayerYield.Phase),
                IsSetOnMine = gamePlayerStop?.IsSetForLocalPlayer ?? false,
                IsSetOnTheirs = gamePlayerStop?.IsSetForNextPlayer ?? false,
                IsYieldToMine = gamePlayerYield.IsYieldForLocalPlayer,
                IsYieldToTheirs = gamePlayerYield.IsYieldForNextPlayer,
            };
        }).ToList();

    /// <summary>Null when it is done, otherwise why it is not.</summary>
    public static string? Run(IGame game, IGamePlayerStopsCollection? stops, CommandT command) => command.Kind switch
    {
        CommandKind.Menu => Choose(game, command.Menu),
        CommandKind.Stop => ToggleStop(game, stops, command),
        CommandKind.Chat => Say(game, command.Text),
        _ => "The agent does not know this",
    };

    private static IEnumerable<(MenuKind Kind, IGameAction Action)> Known(IGame game) => (game.GlobalActions?.ToList() ?? [])
        .Where(gameAction => gameAction.Name is not null && KindsByName.ContainsKey(gameAction.Name))
        .Select(gameAction => (KindsByName[gameAction.Name], gameAction));

    private static string? Choose(IGame game, MenuKind menuKind)
    {
        if (Known(game).FirstOrDefault(entry => entry.Kind == menuKind).Action is not IGameAction gameAction)
            return "This is not possible now";

        switch (menuKind)
        {
            case MenuKind.YieldUntilEndStep:
                // MTGO sends nothing for this one: it is a mark on the end step of the turn being played.
                bool isMine = ReferenceEquals(game.ActivePlayer, GameCapture.FindLocalPlayer(game));
                YieldTo(game, game.GamePlayerYields[GamePhase.EndOfTurn], isMine, isYield: true);
                return null;
            case MenuKind.ClearYields:
                ClearYields(game);
                break;
        }
        game.ExecuteAction(gameAction);
        return null;
    }

    private static string? ToggleStop(IGame game, IGamePlayerStopsCollection? stops, CommandT command)
    {
        // MTGO never stops in the first step and in the last.
        if (command.Phase is Phase.Untap or Phase.Cleanup)
            return "Nobody can act in this step";

        if (command.IsYield)
        {
            IGamePlayerYield? gamePlayerYield = game.GamePlayerYields?.Values
                .FirstOrDefault(candidate => GameReader.ToProtocol<Phase>(candidate.Phase) == command.Phase);
            if (gamePlayerYield is null)
                return "This step does not exist";
            bool isYield = command.IsMine ? gamePlayerYield.IsYieldForLocalPlayer : gamePlayerYield.IsYieldForNextPlayer;
            YieldTo(game, gamePlayerYield, command.IsMine, !isYield);
            return null;
        }

        IGamePlayerStop? gamePlayerStop = stops?.Values
            .FirstOrDefault(candidate => GameReader.ToProtocol<Phase>(candidate.Phase) == command.Phase);
        if (gamePlayerStop is null)
            return "This step does not exist";
        if (command.IsMine)
            gamePlayerStop.IsSetForLocalPlayer = !gamePlayerStop.IsSetForLocalPlayer;
        else
            gamePlayerStop.IsSetForNextPlayer = !gamePlayerStop.IsSetForNextPlayer;
        return null;
    }

    // One at a time, as MTGO does.
    private static void YieldTo(IGame game, IGamePlayerYield gamePlayerYield, bool isMine, bool isYield)
    {
        ClearYields(game);
        if (isMine)
            gamePlayerYield.IsYieldForLocalPlayer = isYield;
        else
            gamePlayerYield.IsYieldForNextPlayer = isYield;
    }

    private static void ClearYields(IGame game)
    {
        foreach (IGamePlayerYield gamePlayerYield in game.GamePlayerYields?.Values.ToList() ?? [])
        {
            gamePlayerYield.IsYieldForLocalPlayer = false;
            gamePlayerYield.IsYieldForNextPlayer = false;
        }
    }

    private static string? Say(IGame game, string? text)
    {
        string line = new((text ?? "").Where(letter => !char.IsControl(letter)).Take(MaxChatLength).ToArray());
        if (string.IsNullOrWhiteSpace(line) || game.ChatChannel is null)
            return "There is no chat";
        game.ChatChannel.Process(ChannelActions.SendMessage(line));
        return null;
    }
}
