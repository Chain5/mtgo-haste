#include "core/interaction.h"

#include <algorithm>
#include <memory>
#include <set>
#include <utility>

#include "core/prompt_text.h"

namespace haste {

namespace protocol = Haste::Protocol;

namespace {

// An option of the prompt, or one of its choices: each is a button of its own.
struct PromptButton {
    const protocol::ActionT* option = nullptr;
    int choice = 0;
    Interaction::Button button;
};

bool mustAnswerInMtgo(const GameState& gameState) {
    const auto& prompt = gameState.game().prompt;
    return prompt && std::ranges::any_of(prompt->options, [](const auto& option) { return option->must_use_mtgo; });
}

std::vector<PromptButton> promptButtons(const GameState& gameState) {
    std::vector<PromptButton> promptButtons;
    if (!gameState.game().prompt || mustAnswerInMtgo(gameState)) {
        return promptButtons; // Not even OK: in MTGO it would confirm an order or a division the player has not seen.
    }
    for (const auto& option : gameState.game().prompt->options) {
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

template <typename T>
bool isIn(const std::vector<T>& values, int value) {
    return std::ranges::find(values, value) != values.end();
}

int countDifferent(const std::vector<std::int32_t>& targetIds) {
    return static_cast<int>(std::set<std::int32_t>(targetIds.begin(), targetIds.end()).size());
}

} // namespace

void Interaction::clickCard(const GameState& gameState, std::int32_t cardId, Click click) {
    if (step_ == Step::Targets) {
        clickTarget(cardId);
        return;
    }
    cancel();
    const auto card = gameState.cardsById().find(cardId);
    if (card == gameState.cardsById().end() || card->second.actions.empty() || answerSeconds_ > 0) {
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
        clickTarget(targetId);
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
        cancel(); // always the last one
        return;
    }

    switch (step_) {
    case Step::Idle:
        if (answerSeconds_ <= 0) {
            const PromptButton pressed = promptButtons(gameState)[buttonIndex];
            protocol::ActionT option = *pressed.option;
            option.choices.clear(); // the button was the choice
            command_.choice = pressed.choice;
            if (!option.damage.empty()) {
                auto division = std::make_unique<protocol::TargetChoiceT>();
                for (const protocol::DamageShareT& share : damage_) {
                    division->target_ids.insert(division->target_ids.end(), static_cast<std::size_t>(share.amount), share.target_id);
                }
                command_.targets.push_back(std::move(division));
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
        finishTargetSet();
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
    targetSetIndex_ = 0;
    chosenTargetIds_.clear();
    notice_.clear();
}

void Interaction::onTableChanged(const GameState& gameState) {
    cancel();
    answerSeconds_ = 0;
    // The same question as before: the player keeps what they had moved.
    std::vector<protocol::DamageShareT> offered = damageToDivide(gameState);
    if (offered != offeredDamage_) {
        damage_ = offered;
        offeredDamage_ = std::move(offered);
    }
}

void Interaction::onRefused(const std::string& reason) {
    cancel();
    answerSeconds_ = 0;
    notice_ = reason;
}

void Interaction::advance(double seconds) {
    answerSeconds_ = std::max(0.0, answerSeconds_ - seconds);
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
        break;
    case Step::Action:
        text = cardName_;
        break;
    case Step::Confirm:
        text = toPlainText(action_.confirm_text);
        break;
    case Step::Choice:
        text = action_.name;
        break;
    case Step::Modes:
        text = cardName_ + ": choose";
        break;
    case Step::Targets:
        text = toPlainText(targetSet().text);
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
            return buttons; // MTGO wants it all assigned.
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
        for (const std::string& choice : action_.choices) {
            buttons.push_back({choice});
        }
        break;
    case Step::Modes:
        for (const auto& mode : action_.modes) {
            buttons.push_back({(isModeChosen(mode->index) ? "[x] " : "") + toPlainText(mode->text)});
        }
        if (canFinishModes()) {
            buttons.push_back({"Done", true});
        }
        break;
    case Step::Targets:
        if (canFinishTargetSet()) {
            buttons.push_back({"Done", true});
        }
        break;
    }
    buttons.push_back({"Cancel"});
    return buttons;
}

bool Interaction::isLegalTarget(std::int32_t targetId) const {
    return step_ == Step::Targets && isIn(targetSet().legal_target_ids, targetId);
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

// Stops at the first step, from this one on, that has something to ask.
void Interaction::proceedTo(Step step) {
    if (step <= Step::Confirm && !action_.confirm_text.empty()) {
        step_ = Step::Confirm;
        return;
    }
    if (step <= Step::Choice && !action_.choices.empty()) {
        step_ = Step::Choice;
        return;
    }
    if (step <= Step::Modes && !action_.modes.empty()) {
        step_ = Step::Modes;
        return;
    }
    for (; targetSetIndex_ < action_.target_sets.size(); ++targetSetIndex_) {
        const bool isNeeded = targetSet().mode < 0 || isModeChosen(targetSet().mode);
        if (isNeeded && !targetSet().legal_target_ids.empty()) {
            step_ = Step::Targets;
            return;
        }
    }

    readyCommand_ = command_;
    sentCardId_ = command_.card_id;
    cancel();
    answerSeconds_ = AnswerTimeoutSeconds; // Until then a double click must not answer the next prompt too.
}

void Interaction::pressMode(std::size_t modeIndex) {
    if (modeIndex >= action_.modes.size()) {
        proceedTo(Step::Targets); // Done
        return;
    }
    const std::uint8_t mode = action_.modes[modeIndex]->index;
    if (isModeChosen(mode)) {
        std::erase(command_.modes, mode);
    } else if (static_cast<int>(command_.modes.size()) < action_.mode_maximum) {
        command_.modes.push_back(mode);
    }
    if (action_.mode_minimum == 1 && action_.mode_maximum == 1 && canFinishModes()) {
        proceedTo(Step::Targets); // "Choose one": the click says it all.
    }
}

void Interaction::clickTarget(std::int32_t targetId) {
    if (!isLegalTarget(targetId)) {
        return;
    }
    const bool isChosen = isIn(chosenTargetIds_, targetId);
    const bool hasRoom = isChosen || countDifferent(chosenTargetIds_) < targetSet().maximum;

    if (targetSet().is_distributed) {
        if (hasRoom && static_cast<int>(chosenTargetIds_.size()) < targetSet().total_to_assign) {
            chosenTargetIds_.push_back(targetId);
        }
        return; // Always closed with Done: the player wants to look at the division.
    }
    if (isChosen) {
        std::erase(chosenTargetIds_, targetId);
    } else if (hasRoom) {
        chosenTargetIds_.push_back(targetId);
    }
    const auto chosenCount = chosenTargetIds_.size();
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
    targetChoice->target_set = static_cast<std::int32_t>(targetSetIndex_);
    targetChoice->target_ids = std::exchange(chosenTargetIds_, {});
    command_.targets.push_back(std::move(targetChoice));
    ++targetSetIndex_;
    proceedTo(Step::Targets);
}

bool Interaction::isModeChosen(int mode) const {
    return isIn(command_.modes, mode);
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
