namespace Haste.Agent;

/// <summary>
/// Every text of the agent that the player can see, in one place
/// </summary>
internal static class Texts
{
    public const string NoGame = "There is no game";
    public const string GameOver = "The game is over";
    public const string GameChanged = "The game has changed: look again";
    public const string Replay = "This is a replay";
    public const string NotPossibleAnyMore = "This is not possible any more";
    public const string NotPossibleNow = "This is not possible now";
    public const string DoThisInMtgo = "Do this one in MTGO";
    public const string MtgoRefused = "MTGO refused it";
    public const string UnknownCommand = "The agent does not know this"; // a client newer than the agent

    public const string DamageCannotBeDivided = "The damage cannot be divided this way";
    public const string NotTheCardsToOrder = "These are not the cards to put in order";
    public const string NumberNotAllowed = "This number is not allowed";
    public const string NothingToChoose = "There is nothing to choose";
    public const string ChoiceDoesNotExist = "This choice does not exist";
    public const string ModesCannotBeChosen = "These modes cannot be chosen";
    public const string TargetsNotLegalTogether = "These targets are not legal together";
    public const string TargetsMissing = "Some targets are missing";
    public const string MoreThanYouCanDivide = "That is more than you can divide";
    public const string LeftToDivide = "Something is left to divide";

    public const string NobodyActsInStep = "Nobody can act in this step";
    public const string StepDoesNotExist = "This step does not exist";
    public const string NoChat = "There is no chat";

    public const string NotTimeToChangeDeck = "It is not the time to change the deck";
    public const string NotTheCardsOfDeck = "These are not the cards of the deck";
    public const string DeckNotAllowed = "MTGO does not allow this deck in this format";
    public const string DeckNotTaken = "MTGO did not take the deck";
    public const string DeckRefused = "MTGO refused the deck";

    public const string AreYouSure = "Are you sure?";
}
