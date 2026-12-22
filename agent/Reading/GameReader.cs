using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Google.FlatBuffers;
using Haste.Agent.Actions;
using Haste.Protocol;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Chat;
using WotC.MtGO.Client.Model.Play;
using WotC.MtGO.Client.Model.Play.Enums;
using ProtocolAction = Haste.Protocol.ActionT;

namespace Haste.Agent.Reading;

/// <summary>
/// Converts one game into protocol updates: the first is a snapshot, later ones hold only what changed. It never
/// modifies the game and never reveals the name of a card hidden from the local player.
/// </summary>
public sealed class GameReader(IGame _game, IGamePlayerStopsCollection? _stops = null)
{
    private readonly FlatBufferBuilder _builder = new(1024);
    private GameInfoT _gameInfo = new();
    private byte[] _gameInfoBytes = [];
    private Dictionary<int, (PlayerT Player, byte[] Bytes)> _players = [];
    private Dictionary<int, (CardT Card, byte[] Bytes)> _cards = [];
    private readonly List<ChatLineT> _chatLines = [];
    private int _readLogCount;
    private int _readChatCount;
    private ulong _sequence;
    private bool _canSpellsCostLess; // True when a permanent on the battlefield may reduce spell costs.
    private readonly Dictionary<int, ulong> _cardSequences = []; // the last update that changed each card
    private (int Turn, Phase Phase, byte ActiveSeat, byte PrioritySeat) _step;
    private ulong _stepSequence; // the last update that changed the turn, the phase or who acts

    /// <summary>
    /// Sequence number of the last update that changed the prompt or a card. Clients compare against it to know whether
    /// their command still matches the table; later updates only change clocks and player totals.
    /// </summary>
    public ulong TableSequence { get; private set; }

    /// <summary>
    /// Whether the table changed under this command since the client sent it. An answer to the prompt (card 0) is stale
    /// after any change: an OK meant for one spell would let the next one resolve. A card's action is stale only when that
    /// card changed, or the step did. Each action of MTGO changes the table twice, once at once and once when the server
    /// confirms it, so a fast click on another card (the next land, the next attacker) would otherwise always be stale.
    /// </summary>
    public bool IsStale(CommandT command)
    {
        if (command.CardId == 0)
            return command.Sequence < TableSequence;
        ulong cardSequence = _cardSequences.TryGetValue(command.CardId, out ulong sequence) ? sequence : ulong.MaxValue; // gone
        return command.Sequence < Math.Max(cardSequence, _stepSequence);
    }

    /// <summary>The rules text behind each requested picture, keyed by CardT.PictureId.</summary>
    public Dictionary<int, string> PictureTexts { get; } = [];

    /// <summary>The full game state as last read, for a newly connected client. The next update continues from it.</summary>
    public UpdateT LastSnapshot() => new()
    {
        Sequence = _sequence,
        IsSnapshot = true,
        Game = _gameInfo,
        Players = _players.Values.Select(entry => entry.Player).ToList(),
        Cards = _cards.Values.Select(entry => entry.Card).ToList(),
        ChatLines = _chatLines,
    };

    /// <summary>Returns null when nothing changed.</summary>
    // ponytail: reads every card on every call (about 1 ms, 31 ms worst case). Subscribe to card events if MTGO stutters.
    public UpdateT? ReadUpdate()
    {
        GameInfoT gameInfo = ReadGameInfo();
        byte[] gameInfoBytes = ToBytes(GameInfo.Pack(_builder, gameInfo));
        Dictionary<int, (PlayerT Player, byte[] Bytes)> players = _game.Players.Select(ReadPlayer)
            .ToDictionary(player => (int)player.Seat, player => (player, ToBytes(Player.Pack(_builder, player))));
        Dictionary<int, (CardT Card, byte[] Bytes)> cards = [];
        int nextRevealedId = -1;
        var gameCards = GameCapture.ReadCards(_game).ToList();
        _canSpellsCostLess = gameCards.Any(gameCard => gameCard.Zone?.CardZone == CardZone.Battlefield && !gameCard.IsFaceDown
            && ActionCosts.CanMakeOthersCheaper(gameCard));
        foreach (IGameCard gameCard in gameCards)
        {
            CardT card = ReadCard(gameCard);
            card.Id = card.Id >= 0 ? card.Id : nextRevealedId--; // MTGO gives every revealed card id -1; make them unique.
            cards[card.Id] = (card, ToBytes(Card.Pack(_builder, card)));
        }

        UpdateT update = new()
        {
            Game = gameInfoBytes.SequenceEqual(_gameInfoBytes) ? null : gameInfo,
            Players = players.Where(entry => HasChanged(_players, entry.Key, entry.Value.Bytes))
                .Select(entry => entry.Value.Player).ToList(),
            Cards = cards.Where(entry => HasChanged(_cards, entry.Key, entry.Value.Bytes)).Select(entry => entry.Value.Card).ToList(),
            RemovedCardIds = _cards.Keys.Where(cardId => !cards.ContainsKey(cardId)).ToList(),
            ChatLines = [.. ReadNewLines(_game.LogChannel, ref _readLogCount, isChat: false), .. ReadNewLines(_game.ChatChannel, ref _readChatCount, isChat: true)],
        };
        (_gameInfo, _gameInfoBytes, _players, _cards) = (gameInfo, gameInfoBytes, players, cards);
        _chatLines.AddRange(update.ChatLines);
        if (update is { Game: null, Players.Count: 0, Cards.Count: 0, RemovedCardIds.Count: 0, ChatLines.Count: 0 })
            return null;

        update.IsSnapshot = _sequence == 0;
        update.Sequence = ++_sequence;
        if (update.Game is not null || update.Cards.Count > 0 || update.RemovedCardIds.Count > 0)
            TableSequence = _sequence;
        update.Cards.ForEach(card => _cardSequences[card.Id] = _sequence);
        update.RemovedCardIds.ForEach(cardId => _cardSequences.Remove(cardId));
        (int, Phase, byte, byte) step = (gameInfo.Turn, gameInfo.Phase, gameInfo.ActiveSeat, gameInfo.PrioritySeat);
        if (step != _step)
            (_step, _stepSequence) = (step, _sequence);
        return update;
    }

    // Mapped by name, not by number: an MTGO update that inserts an enum value would silently shift all the others.
    internal static TProtocol ToProtocol<TProtocol>(Enum mtgoValue)
        where TProtocol : struct =>
        Enum.TryParse(mtgoValue.ToString(), out TProtocol protocolValue) && Enum.IsDefined(typeof(TProtocol), protocolValue)
            ? protocolValue
            : default;

    private static List<ChatLineT> ReadNewLines(IChatChannel? chatChannel, ref int readCount, bool isChat)
    {
        List<IChatMessage> chatMessages = chatChannel?.Messages?.ToList() ?? [];
        var chatLines = chatMessages.Skip(readCount)
            .Select(chatMessage => new ChatLineT
            {
                IsChat = isChat,
                Sender = chatMessage.FromUser?.Name,
                Text = chatMessage.Message,
                Time = TimeOf(chatMessage.Timestamp),
            })
            .ToList();
        readCount = chatMessages.Count;
        return chatLines;
    }

    // Formatted like MTGO does, in the player's locale: "10:08" or "4:17 PM".
    private static string TimeOf(DateTime timestamp) =>
        (timestamp.Kind == DateTimeKind.Utc ? timestamp.ToLocalTime() : timestamp).ToShortTimeString();

    private static bool HasChanged<T>(Dictionary<int, (T, byte[] Bytes)> known, int key, byte[] bytes) =>
        !known.TryGetValue(key, out (T, byte[] Bytes) last) || !last.Bytes.SequenceEqual(bytes);

    private static byte Seat(IGamePlayer? player) => (byte)(player?.SeatNumber ?? 0);

    // Converts names such as PlusOnePlusZero to +1/+0.
    private static string NameOf(WotC.MtGO.Client.Model.Play.Counter counter)
    {
        Match match = Regex.Match(counter.ToString(), "^(Plus|Minus)(Zero|One|Two)(Plus|Minus)(Zero|One|Two)$");
        if (!match.Success)
            return counter.ToString().ToLowerInvariant();

        string Half(int group) => (match.Groups[group].Value == "Plus" ? "+" : "-")
            + (match.Groups[group + 1].Value switch { "Zero" => 0, "One" => 1, _ => 2 });
        return $"{Half(1)}/{Half(3)}";
    }

    private byte[] ToBytes<T>(Offset<T> offset)
        where T : struct
    {
        _builder.Finish(offset.Value);
        byte[] bytes = _builder.SizedByteArray();
        _builder.Clear();
        return bytes;
    }

    private GameInfoT ReadGameInfo() => new()
    {
        GameId = _game.Id,
        Status = ToProtocol<GameStatus>(_game.GameState),
        IsReplay = _game.IsReplay,
        Turn = _game.CurrentTurn,
        Phase = ToProtocol<Phase>(_game.CurrentPhase),
        ActiveSeat = Seat(_game.ActivePlayer),
        PrioritySeat = Seat(_game.PriorityPlayer),
        ClockSeat = Seat(_game.ChessClockRunningPlayer),
        WinnerSeats = _game.WinningPlayers?.Select(Seat).ToList() ?? [],
        Prompt = _game.Prompt is not IGamePrompt gamePrompt ? null : new PromptT
        {
            Text = gamePrompt.Text,
            IsMulligan = gamePrompt.IsMulligan,
            Options = GameActions.OfPrompt(_game).Select(ReadAction).ToList(),
        },
        Menu = GameMenu.Read(_game),
        Stops = GameMenu.ReadStops(_game, _stops),
        MatchId = _game.Match?.MatchId ?? 0,
        FormatName = _game.Match?.PlayFormat?.Name,
        IsMatchOver = _game.Match is IMatch match && (match.Status == MatchStatuses.MatchCompleted || match.WinningPlayers?.Count > 0),
    };

    private PlayerT ReadPlayer(IGamePlayer gamePlayer) => new()
    {
        Seat = Seat(gamePlayer),
        TargetId = gamePlayer.Id,
        Name = gamePlayer.User?.Name,
        IsLocal = gamePlayer.User?.IsMe == true,
        Life = gamePlayer.Life,
        HandCount = gamePlayer.HandCount,
        LibraryCount = gamePlayer.LibraryCount,
        GraveyardCount = gamePlayer.GraveyardCount,
        Poison = gamePlayer.PoisonCounterQuantity,
        Energy = gamePlayer.EnergyCounterQuantity,
        ClockSeconds = (int)gamePlayer.ChessClock.TotalSeconds,
        Mana = GameCapture.ReadManaPool(gamePlayer.ManaPool)
            .Select(manaPoolItem => new ManaT { Color = ToProtocol<Color>(manaPoolItem.Color), Amount = manaPoolItem.Amount })
            .ToList(),
        AvatarId = gamePlayer.User?.CurrentAvatar?.CardDefinition?.Id ?? 0,
        DungeonsCompleted = _game.DungeonCompletions?.Values.SelectMany(timesByPlayer => timesByPlayer)
            .Where(entry => _game.GetPlayerByServerIndex(entry.Key) == gamePlayer).Sum(entry => entry.Value) ?? 0,
    };

    // A dungeon's rules text has one line per room: "Cave Entrance @- Scry 1."
    private static string? DungeonRoomOf(IGameCard gameCard)
    {
        MatchCollection rooms = Regex.Matches(gameCard.RulesText ?? "", @"^(.+?) @- ", RegexOptions.Multiline);
        return rooms.Count > 0 && gameCard.CurrentDungeonRoom >= 0 && gameCard.CurrentDungeonRoom < rooms.Count
            ? rooms[gameCard.CurrentDungeonRoom].Groups[1].Value.Trim()
            : null;
    }

    private static string TextOf(ICardAction cardAction, ITargetSet targetSet)
    {
        string? reminder = string.IsNullOrEmpty(targetSet.AdditionalReminderText)
            ? null
            : targetSet.GetAdditionalReminderText(cardAction);
        if (reminder is null && targetSet.DoubleAmountAfter > 0)
        {
            int limit = targetSet.DoubleAmountAfter;
            reminder = $"From {limit} on, the total is doubled: it cannot be {limit}-{(limit * 2) - 1}, or odd above that.";
        }
        return string.IsNullOrEmpty(reminder) ? targetSet.Description : $"{targetSet.Description} ({reminder})";
    }

    private CardT ReadCard(IGameCard gameCard)
    {
        CardT card = new()
        {
            Id = gameCard.Id,
            SourceId = gameCard.SourceId,
            Zone = ToProtocol<Zone>(gameCard.Zone?.CardZone ?? CardZone.Invalid),
            ZoneSeat = Seat(gameCard.Zone?.Player),
            ZoneIndex = gameCard.OrderedZoneIndex,
            OwnerSeat = Seat(gameCard.Owner),
            ControllerSeat = Seat(gameCard.Controller),
            IsFaceDown = gameCard.IsFaceDown,
            IsTapped = gameCard.IsTapped,
            IsAttacking = gameCard.IsAttacking,
            IsBlocking = gameCard.IsBlocking,
            AttachedToId = gameCard.CardAttachedTo?.Id ?? 0,
            Counters = [],
            Associations = [],
            Subtypes = [],
            Actions = [],
        };
        if (!GameCapture.CanLocalPlayerSee(_game, gameCard))
        {
            card.IsHidden = true;
            return card;
        }

        card.CatalogId = gameCard.Definition?.Id ?? 0;
        card.PictureId = PictureIdOf(gameCard);
        card.Name = gameCard.Name;
        card.Types = gameCard.Types.ToString();
        card.Subtypes = gameCard.Subtypes?.ToList() ?? [];
        card.IsSummoningSick = gameCard.HasSummoningSickness;
        card.Power = gameCard.Power;
        card.Toughness = gameCard.Toughness;
        card.Damage = gameCard.Damage;
        card.Loyalty = gameCard.Loyalty;
        card.Counters = gameCard.Counters?
            .Select(counter => new CounterT { Name = NameOf(counter.Key), Count = counter.Value }).ToList() ?? [];
        card.Associations = gameCard.Associations?
            .Where(association => association.AssociatedTarget is not null)
            .Select(association => new AssociationT
            {
                Kind = association.Value.ToString(),
                TargetId = association.AssociatedTarget.Id,
            }).ToList() ?? [];
        card.DungeonRoom = DungeonRoomOf(gameCard);
        card.Actions = gameCard.Actions?.Select(ReadAction).ToList() ?? [];
        return card;
    }

    // Only for cards with no printed rules text (such as tokens): text changes on other cards are too many to render.
    private int PictureIdOf(IGameCard gameCard)
    {
        if (gameCard.Definition is null || gameCard.IsFaceDown || !string.IsNullOrWhiteSpace(gameCard.Definition.RulesText))
            return 0;

        // Abilities added during the game come first, wrapped in MTGO's @g color markers.
        List<string> added = gameCard.AddedAbilities?
            .Where(ability => ability.Value != MagicCardAbility.TokenThatDoesNotLookLikeOne && !string.IsNullOrWhiteSpace(ability.Name))
            .Select(ability => ability.Name).ToList() ?? [];
        string addedText = string.Join(", ", added).Replace("\r", "").Replace("\n", "@g\n@g");
        string text = (added.Count > 0 ? $"@g{addedText}@g\n" : "") + gameCard.RulesText;
        if (string.IsNullOrWhiteSpace(text))
            return 0;

        // FNV-1a: stable across restarts, because the images persist on disk. The high bit is set so the id is negative and
        // never collides with a catalog id.
        uint hash = 2166136261;
        foreach (char letter in $"{gameCard.Definition.Id}:{text}")
        {
            hash = unchecked((hash ^ letter) * 16777619);
        }
        int pictureId = unchecked((int)(hash | 0x80000000));
        PictureTexts[pictureId] = text;
        return pictureId;
    }

    private ProtocolAction ReadAction(IGameAction gameAction, int index)
    {
        var cardAction = gameAction as ICardAction;
        List<(string Name, int CatalogId, System.Action Choose)> choices = GameActions.ChoicesOf(_game, gameAction);
        ProtocolAction action = new()
        {
            Id = (uint)index,
            Name = gameAction.Name,
            IsDefault = gameAction.IsDefault,
            IsMana = cardAction?.IsManaAbility ?? false,
            ManaCost = cardAction is null || _canSpellsCostLess ? "" : ActionCosts.ManaCostOf(cardAction),
            TargetSets = [],
            Modes = [],
            Damage = [],
            Choices = choices.Select(choice => choice.Name).ToList(),
            ChoiceCatalogIds = choices.Exists(choice => choice.CatalogId != 0) ? choices.Select(choice => choice.CatalogId).ToList() : [],
            OrderedIds = [],
            ConfirmText = GameActions.ConfirmTextOf(gameAction),
            MustUseMtgo = !GameActions.IsSupported(gameAction),
        };
        if (gameAction is ICombatDamageAssignmentAction combatDamageAssignmentAction)
        {
            action.Name = "OK"; // MTGO leaves this action unnamed.
            action.IsDefault = true;
            action.Damage = combatDamageAssignmentAction.Distributions.Select(distribution => new DamageShareT
            {
                TargetId = distribution.Target.Id,
                Minimum = distribution.Minimum,
                Maximum = distribution.Maximum,
                Amount = distribution.Value,
            }).ToList();
        }
        if (gameAction is IOrderingAction orderingAction)
        {
            action.Name = "OK"; // Unnamed too.
            action.IsDefault = true;
            action.OrderedIds = orderingAction.OrderedTargets.Select(gameCard => gameCard.Id).ToList();
        }
        if (gameAction is INumericAction numericAction && GameActions.HasNumberToType(numericAction))
        {
            action.Number = new NumberRangeT
            {
                Minimum = numericAction.Minimum, Maximum = numericAction.Maximum, Initial = numericAction.Initial,
            };
        }
        if (cardAction is null)
            return action;

        List<ChoosableMode> modes = GameActions.ModesOf(cardAction);
        if (GameActions.HasModesToChoose(cardAction))
        {
            action.Modes = modes.Select(mode => new ModeT
            {
                Index = mode.Index, Text = mode.Text, Maximum = mode.Maximum, Weight = mode.Weight,
            }).ToList();
            action.ModeMinimum = (int)cardAction.ModeMinChoices;
            action.ModeMaximum = (int)cardAction.ModeMaxChoices;
        }
        else if (modes.Count > 0)
        {
            // MTGO lists the same action once per mode combination, so the name alone would not tell them apart.
            action.Name = string.Join(" + ", modes.SelectMany(mode => Enumerable.Repeat(mode.Text, mode.Maximum)));
        }

        if (GameActions.NeedsTargets(cardAction))
        {
            action.TargetSets = cardAction.Targets.Select(targetSet => new TargetSetT
            {
                Text = TextOf(cardAction, targetSet),
                Minimum = targetSet.MinimumTargets,
                Maximum = targetSet.MaximumTargets,
                LegalTargetIds = targetSet.LegalTargets?.Select(target => target.Id).ToList() ?? [],
                Mode = (sbyte)(action.Modes.Count == 0 || targetSet.RelatedPropertyKey == 0
                    ? -1
                    : modes.FindIndex(mode => mode.Id == targetSet.RelatedPropertyKey) is var found and >= 0 ? modes[found].Index : -1),
                IsDistributed = targetSet.IsDistributedAmongTargets,
                TotalToAssign = targetSet.TotalToAssign,
                MustAssignAll = GameActions.MustAssignAll(targetSet),
                ConfirmsOwn = cardAction.ConfirmBeforeTargetingOwnCard || targetSet.ConfirmBeforeTargetingOwnCard,
                Comments = targetSet.Comments?.Count > 1 ? targetSet.Comments : [],
            }).ToList();
        }
        return action;
    }
}
