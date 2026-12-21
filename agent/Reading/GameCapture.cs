using System;
using System.Collections.Generic;
using System.Linq;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;

namespace Haste.Agent.Reading;

/// <summary>
/// Phase 0 tool: records more than the protocol carries, to discover how MTGO behaves in situations not seen yet.
/// Reads one game and returns, as JSON lines, only what changed since the previous call. It never modifies the game.
/// A card hidden from the local player is written without its name, even when MTGO has it in memory.
/// </summary>
public sealed class GameCapture(IGame _game)
{
    // Which zones are per-player was found by trial: querying a zone the wrong way throws.
    private static readonly CardZone[] PlayerZones =
    [
        CardZone.Hand, CardZone.Library, CardZone.Graveyard, CardZone.Exile, CardZone.Command, CardZone.Commander,
        CardZone.Planar, CardZone.Effects, CardZone.Revealed, CardZone.Companion,
    ];
    private static readonly CardZone[] SharedZones =
    [
        CardZone.Battlefield, CardZone.Stack, CardZone.LocalExileCanBePlayed, CardZone.OpponentExileCanBePlayed,
        CardZone.LocalTriggers, CardZone.OpponentTriggers, CardZone.Aside, CardZone.Pile1, CardZone.Pile2, CardZone.Pile3,
        CardZone.Sideboard, CardZone.Mutate,
    ];
    private static readonly MagicColors[] ManaColors =
        [MagicColors.White, MagicColors.Blue, MagicColors.Black, MagicColors.Red, MagicColors.Green, MagicColors.Colorless];

    private Dictionary<string, string> _lastLines = [];

    /// <summary>Null when watching someone else's game. LocalPlayerIndex cannot distinguish this case: it is 0 there too.</summary>
    public static IGamePlayer? FindLocalPlayer(IGame game) => game.Players.FirstOrDefault(player => player.User?.IsMe == true);

    // ponytail: serializes every card on every call to find the changes. Subscribe to card events if that gets too slow.
    public List<string> ReadChanges()
    {
        Dictionary<string, string> lines = new() { ["game"] = ToJson("game", DescribeGame()) };
        foreach (IGamePlayer player in _game.Players)
        {
            lines[$"player {player.SeatNumber}"] = ToJson("player", DescribePlayer(player));
        }
        foreach (IGameCard card in ReadCards(_game))
        {
            // All revealed cards share id -1, so the key needs more than the id.
            string key = card.Id >= 0 ? $"card {card.Id}" : $"card {card.Id} {card.Name} {card.Zone?.Player?.SeatNumber}";
            lines[key] = ToJson("card", DescribeCard(card));
        }

        var changes = lines
            .Where(line => !_lastLines.TryGetValue(line.Key, out string? lastLine) || lastLine != line.Value)
            .Select(line => line.Value)
            .ToList();
        changes.AddRange(_lastLines.Keys.Where(key => !lines.ContainsKey(key)).Select(key => ToJson("removed", key)));
        _lastLines = lines;
        return changes;
    }

    private static string ToJson(string kind, object value) =>
        JsonText.Of(new Dictionary<string, object> { [kind] = value });

    // A single property that MTGO fails to return must not abort the whole read: its error is recorded in its place.
    private static Dictionary<string, object?> Read(Dictionary<string, Func<object?>> fields)
    {
        Dictionary<string, object?> values = [];
        foreach (KeyValuePair<string, Func<object?>> field in fields)
        {
            try
            {
                values[field.Key] = field.Value();
            }
            catch (Exception exception)
            {
                values[field.Key] = $"!{exception.GetType().Name}: {exception.Message}";
            }
        }
        return values;
    }

    private Dictionary<string, object?> DescribeGame() => Read(new()
    {
        ["id"] = () => _game.Id,
        ["state"] = () => _game.GameState.ToString(),
        ["isReplay"] = () => _game.IsReplay,
        ["turn"] = () => _game.CurrentTurn,
        ["phase"] = () => _game.CurrentPhase.ToString(),
        ["activeSeat"] = () => _game.ActivePlayer?.SeatNumber,
        ["prioritySeat"] = () => _game.PriorityPlayer?.SeatNumber,
        ["clockSeat"] = () => _game.ChessClockRunningPlayer?.SeatNumber,
        ["prompt"] = () => _game.Prompt is IGamePrompt gamePrompt ? DescribePrompt(gamePrompt) : null,
        ["winnerSeats"] = () => _game.WinningPlayers?.Select(player => player.SeatNumber).ToList(),
    });

    private Dictionary<string, object?> DescribePlayer(IGamePlayer player) => Read(new()
    {
        ["seat"] = () => player.SeatNumber,
        ["id"] = () => player.Id,
        ["isLocal"] = () => ReferenceEquals(player, FindLocalPlayer(_game)),
        ["status"] = () => player.Status.ToString(),
        ["life"] = () => player.Life,
        ["hand"] = () => player.HandCount,
        ["library"] = () => player.LibraryCount,
        ["graveyard"] = () => player.GraveyardCount,
        ["poison"] = () => player.PoisonCounterQuantity,
        ["energy"] = () => player.EnergyCounterQuantity,
        ["clock"] = () => (int)player.ChessClock.TotalSeconds,
        ["mana"] = () => ReadManaPool(player.ManaPool).Select(manaPoolItem => $"{manaPoolItem.Amount} {manaPoolItem.Color}").ToList(),
    });

    // MTGO's mana pool claims to be a collection, but enumerating it throws; it can only be queried one color at a time.
    public static IEnumerable<IManaPoolItem> ReadManaPool(IManaPool? manaPool) =>
        manaPool is null ? [] : ManaColors.SelectMany(color => manaPool[color] ?? []);

    public static IEnumerable<IGameCard> ReadCards(IGame game) => SharedZones.Select(zone => game.GetCardZone(zone))
        .Concat(game.Players.SelectMany(player => PlayerZones.Select(zone => game.GetCardZone(zone, player))))
        .Where(cardZone => cardZone is not null)
        .SelectMany(cardZone => cardZone.ToList());

    public static bool CanLocalPlayerSee(IGame game, IGameCard card)
    {
        IGamePlayer? localPlayer = FindLocalPlayer(game);
        bool isLocal = localPlayer is not null && ReferenceEquals(card.Controller ?? card.Owner, localPlayer);
        return card.Zone?.CardZone switch
        {
            // MTGO exposes library cards only while the player is looking at them (scry, search).
            CardZone.Hand or CardZone.Sideboard or CardZone.Library => isLocal,
            _ => isLocal || !card.IsFaceDown,
        };
    }

    private Dictionary<string, object?> DescribeCard(IGameCard card)
    {
        Dictionary<string, Func<object?>> fields = new()
        {
            ["id"] = () => card.Id,
            ["zone"] = () => card.Zone?.CardZone.ToString(),
            ["zoneSeat"] = () => card.Zone?.Player?.SeatNumber,
            ["ownerSeat"] = () => card.Owner?.SeatNumber,
            ["controllerSeat"] = () => card.Controller?.SeatNumber,
            ["isFaceDown"] = () => card.IsFaceDown,
            ["isTapped"] = () => card.IsTapped,
        };

        if (!CanLocalPlayerSee(_game, card))
        {
            fields["isHidden"] = () => true;
            return Read(fields);
        }

        fields["sourceId"] = () => card.SourceId;
        fields["catalogId"] = () => card.Definition?.Id;
        fields["name"] = () => card.Name;
        fields["types"] = () => card.Types.ToString();
        fields["rulesText"] = () => card.RulesText;
        fields["addedAbilities"] = () => card.AddedAbilities?.Select(ability => ability.Name).ToList();
        fields["power"] = () => card.Power;
        fields["toughness"] = () => card.Toughness;
        fields["damage"] = () => card.Damage;
        fields["loyalty"] = () => card.Loyalty;
        fields["isAttacking"] = () => card.IsAttacking;
        fields["isBlocking"] = () => card.IsBlocking;
        fields["isSummoningSick"] = () => card.HasSummoningSickness;
        fields["isActivatedAbility"] = () => card.IsActivatedAbility;
        fields["isTriggeredAbility"] = () => card.IsTriggeredAbility;
        fields["attachedTo"] = () => card.CardAttachedTo?.Id;
        fields["attackVictim"] = () => card.AttackVictim?.Id;
        fields["zoneIndex"] = () => card.OrderedZoneIndex;
        fields["counters"] = () => card.Counters?.ToDictionary(counter => counter.Key.ToString(), counter => counter.Value);
        fields["associations"] = () => card.Associations?
            .Select(association => $"{association.Value} {association.AssociatedTarget?.Id}").ToList();
        fields["actions"] = () => card.Actions?.Select(DescribeAction).ToList();
        return Read(fields);
    }

    private static Dictionary<string, object?> DescribePrompt(IGamePrompt gamePrompt) => Read(new()
    {
        ["text"] = () => gamePrompt.Text,
        ["promptedPlayer"] = () => gamePrompt.PromptedPlayer,
        ["isAllPlayers"] = () => gamePrompt.IsAllPlayerPrompt,
        ["isMulligan"] = () => gamePrompt.IsMulligan,
        ["options"] = () => gamePrompt.Options?.ToDictionary(
            option => option.Key.ToString(), option => option.Value.Select(DescribeAction).ToList()),
    });

    private static Dictionary<string, object?> DescribeAction(IGameAction gameAction)
    {
        Dictionary<string, Func<object?>> fields = new()
        {
            ["class"] = () => gameAction.GetType().Name,
            ["name"] = () => gameAction.Name,
            ["type"] = () => gameAction.ActionType.ToString(),
            ["flags"] = () => gameAction.ActionFlags,
            ["isDefault"] = () => gameAction.IsDefault,
        };

        switch (gameAction)
        {
            case ICardAction cardAction:
                fields["card"] = () => cardAction.Card?.Id;
                fields["isMana"] = () => cardAction.IsManaAbility;
                fields["hasX"] = () => cardAction.HasXTarget;
                fields["modes"] = () => cardAction.ModeOptions;
                fields["targets"] = () => cardAction.Targets?.Select(targetSet => new Dictionary<string, object?>
                {
                    ["text"] = targetSet.Description,
                    ["min"] = targetSet.MinimumTargets,
                    ["max"] = targetSet.MaximumTargets,
                    ["legal"] = targetSet.LegalTargets?.Select(target => target.Id).ToList(),
                }).ToList();
                break;
            case INumericAction numericAction:
                fields["min"] = () => numericAction.Minimum;
                fields["max"] = () => numericAction.Maximum;
                break;
            case ISelectFromListAction selectFromListAction:
                fields["itemType"] = () => selectFromListAction.ItemType;
                fields["items"] = () => selectFromListAction.AvailableItems?.Select(item => item.Name).ToList();
                break;
            case ISelectPlayerAction selectPlayerAction:
                fields["seats"] = () => selectPlayerAction.AvailablePlayers?.Select(player => player.Value?.SeatNumber).ToList();
                break;
            case IOrderingAction orderingAction:
                fields["cards"] = () => orderingAction.OrderedTargets?.Select(card => card.Id).ToList();
                break;
            case ICombatDamageAssignmentAction combatDamageAssignmentAction:
                fields["card"] = () => combatDamageAssignmentAction.Source?.Id;
                fields["min"] = () => combatDamageAssignmentAction.MinimumTotal;
                fields["max"] = () => combatDamageAssignmentAction.MaximumTotal;
                break;
        }
        return Read(fields);
    }
}
