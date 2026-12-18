#include "core/gesture_actions.hpp"

namespace touchi {

bool GestureActions::onEvent(const GestureEvent& event, const Settings& settings, PadSize pad,
                             ActionCommand& out) {
  const EdgeSettings& edge = settings.edge(event.edge);
  out = ActionCommand{};
  out.edge = event.edge;
  switch (event.type) {
    case GestureEvent::Type::Begin:
      gesture_ = next_++;
      action_ = edge.action;
      edge_ = event.edge;
      travelMm_ = stepTravelMm_ = 0;
      net_ = 0;
      if (!isContinuous(action_)) return false;
      out.kind = ActionCommand::Kind::BeginLevel;
      out.gesture = gesture_;
      out.action = action_;
      return true;

    case GestureEvent::Type::Move: {
      if (gesture_ == 0 || action_ == Action::None) return false;
      out.gesture = gesture_;
      out.action = action_;
      out.edge = edge_;
      if (isContinuous(action_)) {
        const double edgeLength = runsVertically(edge_) ? pad.height : pad.width;
        if (edgeLength <= 0) return false;
        travelMm_ += event.travelMm;
        out.kind = ActionCommand::Kind::Level;
        out.change = travelMm_ / edgeLength * edge.fullSwipePercent / 100.0;
        return true;
      }
      const double stepMm = edge.stepMm > 0 ? edge.stepMm : defaultStepMm(action_);
      stepTravelMm_ += event.travelMm;
      int steps = 0;
      while (stepTravelMm_ >= stepMm) {
        ++steps;
        stepTravelMm_ -= stepMm;
      }
      while (stepTravelMm_ <= -stepMm) {
        --steps;
        stepTravelMm_ += stepMm;
      }
      if (steps == 0) return false;
      net_ += steps;
      out.kind = ActionCommand::Kind::Step;
      out.steps = steps;
      out.net = net_;
      return true;
    }

    case GestureEvent::Type::End:
    case GestureEvent::Type::Cancel: {
      const bool continuous = gesture_ != 0 && isContinuous(action_);
      out.gesture = gesture_;
      out.action = action_;
      out.edge = edge_;
      out.kind = event.type == GestureEvent::Type::Cancel ? ActionCommand::Kind::CancelLevel
                                                          : ActionCommand::Kind::EndLevel;
      gesture_ = 0;
      action_ = Action::None;
      return continuous;
    }
  }
  return false;
}

}  // namespace touchi
