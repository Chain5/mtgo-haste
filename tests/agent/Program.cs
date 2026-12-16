using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using Haste.Agent;
using Haste.Protocol;
using WotC.MtGO.Client.Model;
using WotC.MtGO.Client.Model.Play;

// GameCapture and GameReader against a made-up game, implemented by proxies over MTGO's own interfaces.

IGamePlayer localPlayer = Fake<IGamePlayer>(("SeatNumber", 1), ("Life", 20), ("User", Fake<IUser>(("IsMe", true))));
IGamePlayer opponent = Fake<IGamePlayer>(("SeatNumber", 2), ("Life", 20), ("User", Fake<IUser>()));

// Like MTGO's own pool: enumerating it throws.
IManaPool manaPool = Fake<IManaPool>();
FakeObject.Of(manaPool).GetItem = color => color == MagicColors.Blue
    ? [Fake<IManaPoolItem>(("Amount", 2), ("Color", MagicColors.Blue))]
    : [];
FakeObject.Of(localPlayer)["ManaPool"] = manaPool;

IGameCard island = FakeCard(1, "Island", localPlayer, CardZone.Hand);
IGameCard opponentSecret = FakeCard(2, "Secret in hand", opponent, CardZone.Hand);
IGameCard librarySecret = FakeCard(3, "Secret in library", opponent, CardZone.Library);
IGameCard revealedIsland = FakeCard(-1, "Revealed Island", localPlayer, CardZone.Revealed);
IGameCard revealedSwamp = FakeCard(-1, "Revealed Swamp", localPlayer, CardZone.Revealed);
IGameCard morph = FakeCard(4, "Secret morph", opponent, CardZone.Battlefield);
FakeObject.Of(morph)["IsFaceDown"] = true;

List<IGameCard> cards = [island, opponentSecret, librarySecret, revealedIsland, revealedSwamp, morph];
IGame game = Fake<IGame>(("Players", new List<IGamePlayer> { localPlayer, opponent }), ("LocalPlayerIndex", 0));
FakeObject.Of(game).GetCardZone = (zone, player) => FakeZone(cards.Where(card => card.Zone.CardZone == zone && (player is null || card.Owner == player)));

GameCapture gameCapture = new(game);

List<string> firstReading = gameCapture.ReadChanges();
Check(firstReading.Count == 9, "the first reading has the game, 2 players and 6 cards, two of them with the same id -1");
Check(firstReading.Any(line => line.Contains("Island")), "the player's own hand is named");
Check(!firstReading.Any(line => line.Contains("Secret")), "a card the player cannot see is never named");
Check(gameCapture.ReadChanges().Count == 0, "nothing changed, nothing written");

Check(firstReading.Any(line => line.Contains("2 Blue")), "the mana pool is read");

FakeObject.Of(opponent)["Life"] = 17;
cards.Remove(island);
List<string> changes = gameCapture.ReadChanges();
Check(changes.Count == 2, "only what changed is written");
Check(changes.Any(line => line.Contains("\"life\":17")), "the new life total is written");
Check(changes.Any(line => line.Contains("\"removed\":\"card 1\"")), "a card that is gone is written as removed");

FakeObject.Of(morph)["IsTapped"] = new NotSupportedException("MTGO says no");
changes = gameCapture.ReadChanges();
Check(changes.Count == 1 && changes[0].Contains("MTGO says no"), "a property that fails costs only itself");

IGame otherGame = Fake<IGame>(("Players", new List<IGamePlayer> { opponent }), ("LocalPlayerIndex", 0));
Check(GameCapture.FindLocalPlayer(otherGame) is null, "in somebody else's game nobody is the local player");

// The same game through the protocol.
FakeObject.Of(morph)["IsTapped"] = false;
FakeObject.Of(game)["CurrentPhase"] = GamePhase.Upkeep;
GameReader gameReader = new(game);

UpdateT snapshot = gameReader.ReadUpdate()!;
Check(snapshot.IsSnapshot && snapshot.Sequence == 1, "the first update is a snapshot");
Check(snapshot.Game.Phase == Phase.Upkeep, "the phase is translated");
Check(snapshot.Players.Single(player => player.IsLocal).Mana.Single().Amount == 2, "the mana pool is sent");
Check(snapshot.Cards.Count == 5 && snapshot.Cards.Select(card => card.Id).Distinct().Count() == 5, "revealed cards get their own id");
Check(snapshot.Cards.All(card => card.Name?.Contains("Secret") != true), "a card the player cannot see is sent without its name");
Check(snapshot.Cards.Count(card => card.IsHidden) == 3, "and it is marked as hidden");
Check(gameReader.ReadUpdate() is null, "nothing changed, nothing sent");

FakeObject.Of(morph)["IsTapped"] = true;
cards.Remove(opponentSecret);
UpdateT update = gameReader.ReadUpdate()!;
Check(!update.IsSnapshot && update.Sequence == 2, "the next update follows");
Check(update.Game is null && update.Players.Count == 0, "what did not change is not sent");
Check(update.Cards.Single().IsTapped && update.RemovedCardIds.Single() == 2, "only the changed card and the removed one are sent");
Check(gameReader.LastSnapshot() is { Sequence: 2, Cards.Count: 4 }, "a new client gets the whole game, up to the last update");

Console.WriteLine("OK");

static void Check(bool isTrue, string promise)
{
    if (!isTrue)
    {
        throw new InvalidOperationException($"Broken: {promise}");
    }
}

static T Fake<T>(params (string Name, object Value)[] values)
    where T : class
{
    T fake = DispatchProxy.Create<T, FakeObject>();
    foreach ((string name, object value) in values)
    {
        FakeObject.Of(fake)[name] = value;
    }
    return fake;
}

static IGameCard FakeCard(int id, string name, IGamePlayer owner, CardZone zone) => Fake<IGameCard>(
    ("Id", id), ("Name", name), ("Owner", owner), ("Controller", owner), ("Zone", Fake<ICardZone>(("CardZone", zone), ("Player", owner))));

static ICardZone FakeZone(IEnumerable<IGameCard> cards)
{
    ICardZone cardZone = Fake<ICardZone>();
    FakeObject.Of(cardZone).Cards = cards.ToList();
    return cardZone;
}

/// <summary>Answers every property with the value it was given, or with the default of its type.</summary>
public class FakeObject : DispatchProxy
{
    private readonly Dictionary<string, object> _values = [];

    public Func<CardZone, IGamePlayer?, ICardZone>? GetCardZone { get; set; }

    public Func<MagicColors, IEnumerable<IManaPoolItem>>? GetItem { get; set; }

    public List<IGameCard>? Cards { get; set; }

    public object this[string name]
    {
        set => _values[name] = value;
    }

    public static FakeObject Of(object fake) => (FakeObject)fake;

    protected override object? Invoke(MethodInfo? targetMethod, object?[]? args)
    {
        switch (targetMethod!.Name)
        {
            case "GetCardZone":
                return GetCardZone!((CardZone)args![0]!, args.Length > 1 ? (IGamePlayer?)args[1] : null);
            case "get_Item" when GetItem is not null:
                return GetItem((MagicColors)args![0]!);
            case "GetEnumerator":
                return Cards?.GetEnumerator() ?? throw new NotSupportedException("Operation not supported");
            case "get_Count" when targetMethod.DeclaringType != typeof(IGame):
                return Cards?.Count ?? 0;
            case "CopyTo":
                Cards!.CopyTo((IGameCard[])args![0]!, (int)args[1]!);
                return null;
        }
        if (_values.TryGetValue(targetMethod.Name.Replace("get_", ""), out object? value))
        {
            return value is Exception exception ? throw exception : value;
        }
        return targetMethod.ReturnType.IsValueType && targetMethod.ReturnType != typeof(void)
            ? Activator.CreateInstance(targetMethod.ReturnType)
            : null;
    }
}
