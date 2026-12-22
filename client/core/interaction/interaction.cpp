#include "core/interaction/interaction.h"

#include <algorithm>
#include <memory>
#include <set>
#include <utility>

#include "core/interaction/prompt_text.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

// A prompt option, or one of its choices: each gets its own button.
struct PromptButton {
    const protocol::ActionT* option = nullptr;
    int choice = 0;
    Interaction::Button button;
};

constexpr std::size_t MaxChoiceButtons = 24;

bool isListed(const protocol::ActionT& action) {
    return action.number || !action.choice_catalog_ids.empty() || action.choices.size() > MaxChoiceButtons;
}

bool mustAnswerInMtgo(const GameState& gameState) {
    const auto& prompt = gameState.game().prompt;
    return prompt && std::ranges::any_of(prompt->options, [](const auto& option) { return option->must_use_mtgo; });
}

std::vector<PromptButton> promptButtons(const GameState& gameState) {
    std::vector<PromptButton> promptButtons;
    if (!gameState.game().prompt || mustAnswerInMtgo(gameState)) {
        // Not even OK: in MTGO it would confirm an order or a damage division the player has not seen.
        return promptButtons;
    }
    for (const auto& option : gameState.game().prompt->options) {
        if (isListed(*option)) {
            promptButtons.push_back({option.get(), 0, {"Choose"}});
            continue;
        }
        if (option->choices.empty()) {
            promptButtons.push_back({option.get(), 0, {option->name, option->is_default}});
        }
        for (std::size_t choice = 0; choice < option->choices.size(); ++choice) {
            promptButtons.push_back({option.get(), static_cast<int>(choice), {option->choices[choice]}});
        }
    }
    return promptButtons;
}

std::vector<protocol::DamageShareT> damageToDivide(const GameState& gameState) {
    std::vector<protocol::DamageShareT> shares;
    if (gameState.game().prompt && !mustAnswerInMtgo(gameState)) {
        for (const auto& option : gameState.game().prompt->options) {
            for (const auto& share : option->damage) {
                shares.push_back(*share);
            }
        }
    }
    return shares;
}

std::vector<std::int32_t> cardsToOrder(const GameState& gameState) {
    if (gameState.game().prompt && !mustAnswerInMtgo(gameState)) {
        for (const auto& option : gameState.game().prompt->options) {
            if (!option->ordered_ids.empty()) {
                return option->ordered_ids;
            }
        }
    }
    return {};
}

template <typename T>
bool isIn(const std::vector<T>& values, int value) {
    return std::ranges::find(values, value) != values.end();
}

bool isLocal(const GameState& gameState, std::uint8_t seat) {
    const auto player = gameState.playersBySeat().find(seat);
    return player != gameState.playersBySeat().end() && player->second.is_local;
}

int countDifferent(const std::vector<std::int32_t>& targetIds) {
    return static_cast<int>(std::set<std::int32_t>(targetIds.begin(), targetIds.end()).size());
}

} // namespace

void Interaction::clickCard(const GameState& gameState, std::int32_t cardId, Click click) {
    if (step_ == Step::Targets) {
        clickTarget(&gameState, cardId);
        return;
    }
    cancel();
    if (orderOf(cardId) > 0) {
        pickInOrder(cardId);
        return;
    }
    const bool isDoubleClick = cardId == lastClickedId_ && secondsSinceClick_ < DoubleClickSeconds;
    lastClickedId_ = cardId;
    secondsSinceClick_ = 0;
    if (answerSeconds_ > 0) {
        if (!isDoubleClick && queuedClicks_.size() < MaxQueueClicks) {
            queuedClicks_.push_back({cardId, click});
        }
        return;
    }
    useCard(gameState, cardId, click);
}

// What a click on a card does once MTGO is ready for it: right away, or when the click comes out of the queue.
void Interaction::useCard(const GameState& gameState, std::int32_t cardId, Click click) {
    const auto card = gameState.cardsById().find(cardId);
    if (card == gameState.cardsById().end() || card->second.actions.empty()) {
        return;
    }

    cardName_ = card->second.name;
    const auto& actions = card->second.actions;
    const auto manaAction = std::ranges::find_if(actions, [](const auto& action) { return action->is_mana; });
    if (click == Click::Mana && manaAction != actions.end()) {
        start(cardId, **manaAction);
        return;
    }
    if (actions.size() == 1 && click != Click::List) {
        start(cardId, *actions.front());
        return;
    }
    step_ = Step::Action;
    cardId_ = cardId;
    for (const auto& action : actions) {
        menu_.push_back(*action);
    }
}

void Interaction::clickPlayer(std::int32_t targetId) {
    if (step_ == Step::Targets) {
        clickTarget(nullptr, targetId);
    }
}

void Interaction::choose(std::int32_t choice) {
    if (listedChoice() != nullptr) {
        command_.choice = choice;
        proceedTo(Step::Modes);
    }
}

void Interaction::changeDamage(std::int32_t targetId, int change) {
    const std::optional<Damage> damage = damageOn(targetId);
    if (damage && (change > 0 ? damage->canIncrease : damage->canDecrease)) {
        std::ranges::find(damage_, targetId, &protocol::DamageShareT::target_id)->amount += change > 0 ? 1 : -1;
    }
}

void Interaction::press(const GameState& gameState, std::size_t buttonIndex) {
    const std::size_t buttonCount = buttons(gameState).size();
    if (buttonIndex >= buttonCount) {
        return;
    }
    if (step_ != Step::Idle && buttonIndex == buttonCount - 1) {
        cancel(); // Cancel is always the last button
        return;
    }

    switch (step_) {
    case Step::Idle:
        if (answerSeconds_ <= 0) {
            const PromptButton pressed = promptButtons(gameState)[buttonIndex];
            protocol::ActionT option = *pressed.option;
            if (!isListed(option)) {
                option.choices.clear(); // the button itself was the choice
            }
            command_.choice = pressed.choice;
            if (!option.damage.empty()) {
                auto division = std::make_unique<protocol::TargetChoiceT>();
                for (const protocol::DamageShareT& share : damage_) {
                    division->target_ids.insert(division->target_ids.end(), static_cast<std::size_t>(share.amount), share.target_id);
                }
                command_.targets.push_back(std::move(division));
            }
            if (!option.ordered_ids.empty()) {
                auto order = std::make_unique<protocol::TargetChoiceT>();
                order->target_ids = order_;
                command_.targets.push_back(std::move(order));
            }
            cardName_.clear();
            start(0, option);
        }
        break;
    case Step::Action:
        start(cardId_, protocol::ActionT(menu_[buttonIndex]));
        break;
    case Step::Confirm:
        proceedTo(Step::Choice);
        break;
    case Step::Choice:
        command_.choice = static_cast<std::int32_t>(buttonIndex);
        proceedTo(Step::Modes);
        break;
    case Step::Modes:
        pressMode(buttonIndex);
        break;
    case Step::Targets:
        if (ownTargetName_.empty()) {
            finishTargetSet();
        } else {
            ownTargetName_.clear(); // the Yes button
            finishIfFull();
        }
        break;
    }
}

void Interaction::pressDefault(const GameState& gameState) {
    const std::vector<Button> currentButtons = buttons(gameState);
    const auto defaultButton = std::ranges::find_if(currentButtons, &Button::isDefault);
    if (defaultButton != currentButtons.end()) {
        press(gameState, static_cast<std::size_t>(defaultButton - currentButtons.begin()));
    }
}

void Interaction::pressNamed(const GameState& gameState, std::string_view text) {
    const std::vector<Button> currentButtons = buttons(gameState);
    const auto button = std::ranges::find(currentButtons, text, &Button::text);
    if (button != currentButtons.end()) {
        press(gameState, static_cast<std::size_t>(button - currentButtons.begin()));
    }
}

void Interaction::cancel() {
    step_ = Step::Idle;
    menu_.clear();
    command_ = {};
    neededSets_.clear();
    neededSetIndex_ = 0;
    chosenTargetIds_.clear();
    ownTargetName_.clear();
    notice_.clear();
}

void Interaction::onTableChanged(const GameState& gameState) {
    const double waitSeconds = answerSeconds_;
    cancel();
    answerSeconds_ = 0;
    // If MTGO asks the same question again, keep the changes the player made.
    std::vector<protocol::DamageShareT> offered = damageToDivide(gameState);
    if (offered != offeredDamage_) {
        damage_ = offered;
        offeredDamage_ = std::move(offered);
    }
    if (std::vector<std::int32_t> offeredOrder = cardsToOrder(gameState); offeredOrder != offeredOrder_) {
        order_ = offeredOrder;
        offeredOrder_ = std::move(offeredOrder);
        pickedCount_ = 0;
    }
    // A listed choice opens automatically. Cancel closes it, so the player can look at the table or use another option.
    const std::vector<PromptButton> options = promptButtons(gameState);
    if (const auto listed = std::ranges::find_if(options, [](const PromptButton& option) { return isListed(*option.option); });
        listed != options.end()) {
        cardName_.clear();
        start(0, *listed->option);
    }

    // A click made while waiting runs now, on the new table. If it no longer leads straight to a command (the card has
    // nothing left to do, or MTGO asks something), the rest of the queue was meant for another moment.
    if (step_ != Step::Idle) {
        queuedClicks_.clear();
    } else if (!queuedClicks_.empty()) {
        // MTGO hides a card's actions until the server confirms the last one, as on an attacker just declared: wait for
        // them, until the answer times out, so that a second click on the same card is not lost.
        const auto card = gameState.cardsById().find(queuedClicks_.front().cardId);
        if (card != gameState.cardsById().end() && card->second.actions.empty() && waitSeconds > 0) {
            answerSeconds_ = waitSeconds;
            return;
        }
        const QueueClick queued = queuedClicks_.front();
        queuedClicks_.pop_front();
        useCard(gameState, queued.cardId, queued.click);
        if (!readyCommand_) {
            queuedClicks_.clear();
        }
    }
}

void Interaction::onRefused(const std::string& reason) {
    cancel();
    answerSeconds_ = 0;
    notice_ = reason;
    queuedClicks_.clear();
}

void Interaction::advance(double seconds) {
    if (answerSeconds_ > 0 && answerSeconds_ <= seconds) {
        queuedClicks_.clear(); // no answer came: the queued clicks would land on a table the player no longer expects
    }
    answerSeconds_ = std::max(0.0, answerSeconds_ - seconds);
    secondsSinceClick_ += seconds;
}

bool Interaction::isQueued(std::int32_t cardId) const {
    return std::ranges::find(queuedClicks_, cardId, &QueueClick::cardId) != queuedClicks_.end();
}

std::optional<protocol::CommandT> Interaction::takeCommand() {
    return std::exchange(readyCommand_, std::nullopt);
}

std::string Interaction::text(const GameState& gameState) const {
    std::string text;
    switch (step_) {
    case Step::Idle:
        text = gameState.game().prompt ? toPlainText(gameState.game().prompt->text) : "";
        if (mustAnswerInMtgo(gameState)) {
            text += "\n\nAnswer this one in MTGO.";
        }
        if (!damage_.empty()) {
            text += "\n\nStill to assign: " + std::to_string(unassignedDamage());
        }
        if (!order_.empty()) {
            text += "\n\nClick the cards in the order you want, the first one first.";
        }
        break;
    case Step::Action:
        text = cardName_;
        break;
    case Step::Confirm:
        text = toPlainText(action_.confirm_text);
        break;
    case Step::Choice:
        text = command_.card_id == 0 && gameState.game().prompt ? toPlainText(gameState.game().prompt->text) : action_.name;
        break;
    case Step::Modes:
        text = cardName_ + ": choose";
        if (action_.mode_maximum > 1) {
            text += action_.mode_minimum == action_.mode_maximum ? " " : " up to ";
            text += std::to_string(action_.mode_maximum);
        }
        if (std::ranges::any_of(action_.modes, [](const auto& mode) { return mode->maximum > 1; })) {
            text += "\n\nClick one again to choose it once more.";
        }
        break;
    case Step::Targets:
        if (!ownTargetName_.empty()) {
            return "Do you want to target your own " + ownTargetName_ + "?";
        }
        text = toPlainText(targetSet().text);
        if (targetSet().comments.size() > chosenTargetIds_.size()) {
            text += "\n\nNow: " + toPlainText(targetSet().comments[chosenTargetIds_.size()]);
        }
        if (targetSet().maximum > 1 && !targetSet().is_distributed) {
            text += "\n\nChosen: " + std::to_string(chosenTargetIds_.size());
        }
        if (targetSet().is_distributed) {
            text += "\n\nAssigned: " + std::to_string(chosenTargetIds_.size());
            if (targetSet().must_assign_all) {
                text += " of " + std::to_string(targetSet().total_to_assign);
            }
            text += ". Click a target again to add one.";
        }
        break;
    }
    return notice_.empty() ? text : text + "\n\n" + notice_;
}

std::vector<Interaction::Button> Interaction::buttons(const GameState& gameState) const {
    std::vector<Button> buttons;
    switch (step_) {
    case Step::Idle:
        if (unassignedDamage() > 0) {
            return buttons; // MTGO requires all the damage to be assigned.
        }
        for (const PromptButton& promptButton : promptButtons(gameState)) {
            buttons.push_back(promptButton.button);
        }
        return buttons;
    case Step::Action:
        for (const protocol::ActionT& action : menu_) {
            buttons.push_back({toPlainText(action.name)});
        }
        break;
    case Step::Confirm:
        buttons.push_back({"Go on"});
        break;
    case Step::Choice:
        if (!isListed(action_)) {
            for (const std::string& choice : action_.choices) {
                buttons.push_back({choice});
            }
        }
        break;
    case Step::Modes:
        for (const auto& mode : action_.modes) {
            const auto count = std::ranges::count(command_.modes, mode->index);
            const std::string mark = count > 1 ? "[x" + std::to_string(count) + "] " : count == 1 ? "[x] " : "";
            buttons.push_back({mark + toPlainText(mode->text)});
        }
        if (canFinishModes()) {
            buttons.push_back({"Done", true});
        }
        break;
    case Step::Targets:
        if (!ownTargetName_.empty()) {
            buttons.push_back({"Yes"});
        } else if (canFinishTargetSet()) {
            buttons.push_back({"Done", true});
        }
        break;
    }
    buttons.push_back({"Cancel"});
    return buttons;
}

bool Interaction::isLegalTarget(std::int32_t targetId) const {
    return step_ == Step::Targets && ownTargetName_.empty() && isIn(targetSet().legal_target_ids, targetId);
}

int Interaction::timesChosen(std::int32_t targetId) const {
    auto count = std::ranges::count(chosenTargetIds_, targetId);
    for (const auto& targetChoice : command_.targets) {
        count += std::ranges::count(targetChoice->target_ids, targetId);
    }
    return static_cast<int>(count);
}

std::optional<Interaction::Damage> Interaction::damageOn(std::int32_t targetId) const {
    const auto share = std::ranges::find(damage_, targetId, &protocol::DamageShareT::target_id);
    if (step_ != Step::Idle || share == damage_.end()) {
        return std::nullopt;
    }
    return Damage{share->amount, !isWaiting() && share->amount > share->minimum,
                  !isWaiting() && share->amount < share->maximum && unassignedDamage() > 0};
}

int Interaction::orderOf(std::int32_t cardId) const {
    const auto place = std::ranges::find(order_, cardId);
    return step_ != Step::Idle || isWaiting() || place == order_.end() ? 0 : static_cast<int>(place - order_.begin()) + 1;
}

const protocol::ActionT* Interaction::listedChoice() const {
    return step_ == Step::Choice && isListed(action_) ? &action_ : nullptr;
}

void Interaction::start(std::int32_t cardId, const protocol::ActionT& action) {
    if (action.must_use_mtgo) {
        onRefused("Do this one in MTGO.");
        return;
    }
    action_ = action;
    command_.card_id = cardId;
    command_.action_id = action.id;
    notice_.clear();
    proceedTo(Step::Confirm);
}

// Stops at the first step, starting from this one, that has something to ask.
void Interaction::proceedTo(Step step) {
    if (step <= Step::Confirm && !action_.confirm_text.empty()) {
        step_ = Step::Confirm;
        return;
    }
    if (step <= Step::Choice && (!action_.choices.empty() || action_.number)) {
        step_ = Step::Choice;
        return;
    }
    if (step <= Step::Modes && !action_.modes.empty()) {
        step_ = Step::Modes;
        return;
    }
    if (neededSets_.empty()) {
        std::ranges::sort(command_.modes);
        std::vector<int> modes(command_.modes.begin(), command_.modes.end());
        modes.insert(modes.begin(), -1); // the sets needed regardless of the modes
        for (const int mode : modes) {
            for (std::size_t index = 0; index < action_.target_sets.size(); ++index) {
                if (action_.target_sets[index]->mode == mode) {
                    neededSets_.push_back(index);
                }
            }
        }
    }
    for (; neededSetIndex_ < neededSets_.size(); ++neededSetIndex_) {
        if (!targetSet().legal_target_ids.empty()) {
            step_ = Step::Targets;
            return;
        }
    }

    readyCommand_ = command_;
    sentCardId_ = command_.card_id;
    cancel();
    // Wait for the answer, so that the second click of a double click does not also answer the next prompt.
    answerSeconds_ = AnswerTimeoutSeconds;
}

void Interaction::pressMode(std::size_t modeIndex) {
    if (modeIndex >= action_.modes.size()) {
        proceedTo(Step::Targets); // the Done button
        return;
    }
    const protocol::ModeT& mode = *action_.modes[modeIndex];
    if (canAddMode(mode)) {
        command_.modes.push_back(mode.index);
    } else {
        std::erase(command_.modes, mode.index);
    }
    if (action_.mode_minimum == 1 && action_.mode_maximum == 1 && canFinishModes()) {
        proceedTo(Step::Targets); // "Choose one": the click is the whole answer.
    }
}

bool Interaction::canAddMode(const protocol::ModeT& mode) const {
    int weight = mode.weight;
    for (const auto& other : action_.modes) {
        weight += static_cast<int>(std::ranges::count(command_.modes, other->index)) * other->weight;
    }
    return std::ranges::count(command_.modes, mode.index) < mode.maximum && weight <= action_.mode_maximum;
}

// The cards already clicked stay first, and this one goes right after them. Clicking a card that was already picked
// (which includes any click once all are picked) starts over.
void Interaction::pickInOrder(std::int32_t cardId) {
    const auto place = std::ranges::find(order_, cardId);
    if (static_cast<std::size_t>(place - order_.begin()) < pickedCount_) {
        pickedCount_ = 0;
    }
    std::rotate(order_.begin() + static_cast<std::ptrdiff_t>(pickedCount_), place, place + 1);
    ++pickedCount_;
}

// gameState is null when the target is a player, who needs no confirmation.
void Interaction::clickTarget(const GameState* gameState, std::int32_t targetId) {
    if (!isLegalTarget(targetId)) {
        return;
    }
    const bool isChosen = isIn(chosenTargetIds_, targetId);
    const bool hasRoom = isChosen || countDifferent(chosenTargetIds_) < targetSet().maximum;
    const auto add = [&] {
        chosenTargetIds_.push_back(targetId);
        if (gameState != nullptr && targetSet().confirms_own && !isChosen) {
            const auto card = gameState->cardsById().find(targetId);
            if (card != gameState->cardsById().end() && isLocal(*gameState, card->second.controller_seat)) {
                ownTargetName_ = card->second.name;
            }
        }
    };

    if (targetSet().is_distributed) {
        if (hasRoom && static_cast<int>(chosenTargetIds_.size()) < targetSet().total_to_assign) {
            add();
        }
        return; // Always finished with Done, so the player can review the division.
    }
    if (isChosen) {
        // When each target has its own effect, only the last one can be removed: removing another would shift the
        // effects of the targets after it.
        if (targetSet().comments.empty() || chosenTargetIds_.back() == targetId) {
            std::erase(chosenTargetIds_, targetId);
        }
    } else if (hasRoom) {
        add();
    }
    finishIfFull();
}

void Interaction::finishIfFull() {
    const auto chosenCount = chosenTargetIds_.size();
    if (!ownTargetName_.empty() || targetSet().is_distributed) {
        return;
    }
    if (static_cast<int>(chosenCount) == targetSet().maximum || chosenCount == targetSet().legal_target_ids.size()) {
        finishTargetSet();
    }
}

int Interaction::unassignedDamage() const {
    int unassigned = 0;
    for (const protocol::DamageShareT& share : offeredDamage_) {
        unassigned += share.amount;
    }
    for (const protocol::DamageShareT& share : damage_) {
        unassigned -= share.amount;
    }
    return unassigned;
}

void Interaction::finishTargetSet() {
    if (!canFinishTargetSet()) {
        return;
    }
    auto targetChoice = std::make_unique<protocol::TargetChoiceT>();
    targetChoice->target_set = static_cast<std::int32_t>(neededSets_[neededSetIndex_]);
    targetChoice->target_ids = std::exchange(chosenTargetIds_, {});
    command_.targets.push_back(std::move(targetChoice));
    ++neededSetIndex_;
    proceedTo(Step::Targets);
}

bool Interaction::canFinishModes() const {
    const auto chosenCount = static_cast<int>(command_.modes.size());
    return chosenCount >= action_.mode_minimum && chosenCount <= action_.mode_maximum;
}

bool Interaction::canFinishTargetSet() const {
    const bool isAssigned = !targetSet().must_assign_all || static_cast<int>(chosenTargetIds_.size()) == targetSet().total_to_assign;
    return countDifferent(chosenTargetIds_) >= targetSet().minimum && isAssigned;
}

} // namespace haste
