using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using Google.FlatBuffers;
using Haste.Protocol;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Chat;
using WotC.MtGO.Client.Model.Play;
using ProtocolAction = Haste.Protocol.ActionT;

namespace Haste.Agent;

/// <summary>
/// Turns one game into protocol updates: the first is a snapshot, the next ones hold only what changed. It never changes
/// the game, and it never names a card the local player cannot see.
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
    private bool _canSpellsCostLess; // because of something on the battlefield

    /// <summary>
    /// The last update that changed the prompt or a card. Who has seen it knows what they are answering to: after it, only
    /// clocks and other totals of the players have moved.
    /// </summary>
    public ulong TableSequence { get; private set; }

    /// <summary>The whole game as last read, for a client that connects now. The next update follows it.</summary>
    public UpdateT LastSnapshot() => new()
    {
        Sequence = _sequence,
        IsSnapshot = true,
        Game = _gameInfo,
        Players = _players.Values.Select(entry => entry.Player).ToList(),
        Cards = _cards.Values.Select(entry => entry.Card).ToList(),
        ChatLines = _chatLines,
    };

    /// <summary>Null when nothing changed.</summary>
    // ponytail: reads every card every time (1 ms, 31 at worst). Subscribe to the card events if MTGO stutters.
    public UpdateT? ReadUpdate()
    {
        GameInfoT gameInfo = ReadGameInfo();
        byte[] gameInfoBytes = ToBytes(GameInfo.Pack(_builder, gameInfo));
        Dictionary<int, (PlayerT Player, byte[] Bytes)> players = _game.Players.Select(ReadPlayer)
            .ToDictionary(player => (int)player.Seat, player => (player, ToBytes(Player.Pack(_builder, player))));
        Dictionary<int, (CardT Card, byte[] Bytes)> cards = [];
        int nextRevealedId = -1;
        List<IGameCard> gameCards = GameCapture.ReadCards(_game).ToList();
        _canSpellsCostLess = gameCards.Any(gameCard => gameCard.Zone?.CardZone == CardZone.Battlefield && !gameCard.IsFaceDown
            && ActionCosts.CanMakeOthersCheaper(gameCard));
        foreach (IGameCard gameCard in gameCards)
        {
            CardT card = ReadCard(gameCard);
            card.Id = card.Id >= 0 ? card.Id : nextRevealedId--; // MTGO gives -1 to every revealed card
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
        return update;
    }

    // By name and not by number: an MTGO update that inserts a value would silently shift all the others.
    internal static TProtocol ToProtocol<TProtocol>(Enum mtgoValue)
        where TProtocol : struct =>
        Enum.TryParse(mtgoValue.ToString(), out TProtocol protocolValue) && Enum.IsDefined(typeof(TProtocol), protocolValue)
            ? protocolValue
            : default;

    private static List<ChatLineT> ReadNewLines(IChatChannel? chatChannel, ref int readCount, bool isChat)
    {
        List<IChatMessage> chatMessages = chatChannel?.Messages?.ToList() ?? [];
        var chatLines = chatMessages.Skip(readCount)
            .Select(chatMessage => new ChatLineT { IsChat = isChat, Sender = chatMessage.FromUser?.Name, Text = chatMessage.Message })
            .ToList();
        readCount = chatMessages.Count;
        return chatLines;
    }

    private static bool HasChanged<T>(Dictionary<int, (T, byte[] Bytes)> known, int key, byte[] bytes) =>
        !known.TryGetValue(key, out (T, byte[] Bytes) last) || !last.Bytes.SequenceEqual(bytes);

    private static byte Seat(IGamePlayer? player) => (byte)(player?.SeatNumber ?? 0);

    // PlusOnePlusZero is +1/+0.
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
    };

    private static PlayerT ReadPlayer(IGamePlayer gamePlayer) => new()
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
    };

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
            Actions = [],
        };
        if (!GameCapture.CanLocalPlayerSee(_game, gameCard))
        {
            card.IsHidden = true;
            return card;
        }

        card.CatalogId = gameCard.Definition?.Id ?? 0;
        card.Name = gameCard.Name;
        card.Types = gameCard.Types.ToString();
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
        card.Actions = gameCard.Actions?.Select(ReadAction).ToList() ?? [];
        return card;
    }

    private ProtocolAction ReadAction(IGameAction gameAction, int index)
    {
        var cardAction = gameAction as ICardAction;
        var choices = GameActions.ChoicesOf(_game, gameAction).Select(choice => choice.Name).ToList();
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
            Choices = choices.Count <= GameActions.MaxChoices ? choices : [],
            ConfirmText = GameActions.ConfirmTextOf(gameAction),
            MustUseMtgo = choices.Count > GameActions.MaxChoices || !GameActions.IsSupported(gameAction),
        };
        if (gameAction is ICombatDamageAssignmentAction combatDamageAssignmentAction)
        {
            action.Name = "OK"; // MTGO gives it no name
            action.IsDefault = true;
            action.Damage = combatDamageAssignmentAction.Distributions.Select(distribution => new DamageShareT
            {
                TargetId = distribution.Target.Id,
                Minimum = distribution.Minimum,
                Maximum = distribution.Maximum,
                Amount = distribution.Value,
            }).ToList();
        }
        if (cardAction is null)
            return action;

        List<(byte Index, uint Id, string Text)> modes = GameActions.ModesOf(cardAction);
        if (GameActions.HasModesToChoose(cardAction))
        {
            action.Modes = modes.Select(mode => new ModeT { Index = mode.Index, Text = mode.Text }).ToList();
            action.ModeMinimum = (int)cardAction.ModeMinChoices;
            action.ModeMaximum = (int)cardAction.ModeMaxChoices;
        }
        else if (modes.Count > 0)
        {
            // MTGO lists the same action once for every combination of modes: the name alone would not tell them apart.
            action.Name = string.Join(" + ", modes.Select(mode => mode.Text));
        }

        if (GameActions.NeedsTargets(cardAction))
        {
            action.TargetSets = cardAction.Targets.Select(targetSet => new TargetSetT
            {
                Text = targetSet.Description,
                Minimum = targetSet.MinimumTargets,
                Maximum = targetSet.MaximumTargets,
                LegalTargetIds = targetSet.LegalTargets?.Select(target => target.Id).ToList() ?? [],
                Mode = (sbyte)(action.Modes.Count == 0 || targetSet.RelatedPropertyKey == 0
                    ? -1
                    : modes.FindIndex(mode => mode.Id == targetSet.RelatedPropertyKey) is var found and >= 0 ? modes[found].Index : -1),
                IsDistributed = targetSet.IsDistributedAmongTargets,
                TotalToAssign = targetSet.TotalToAssign,
                MustAssignAll = GameActions.MustAssignAll(targetSet),
            }).ToList();
        }
        return action;
    }
}
