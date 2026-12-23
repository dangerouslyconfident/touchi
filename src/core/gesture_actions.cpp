#include "core/gesture_actions.hpp"

#include <algorithm>

namespace touchi {

double speedGain(double mmPerSecond) {
  constexpr double kPivot = 120;  // mm/s that counts one for one
  return std::clamp(0.35 + 0.65 * mmPerSecond / kPivot, 0.35, 3.0);
}

bool GestureActions::onEvent(const GestureEvent& event, const EdgeSet& edges, PadSize pad,
                             ActionCommand& out) {
  out = ActionCommand{};
  out.edge = event.edge;
  switch (event.type) {
    case GestureEvent::Type::Begin: {
      const EdgeSettings& edge = edges[static_cast<int>(event.edge)];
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
    }

    case GestureEvent::Type::Move: {
      if (gesture_ == 0 || action_ == Action::None) return false;
      const EdgeSettings& edge = edges[static_cast<int>(edge_)];
      out.gesture = gesture_;
      out.action = action_;
      out.edge = edge_;
      const double travel =
          edge.speedSensitive ? event.travelMm * speedGain(event.speedMmS) : event.travelMm;
      if (isContinuous(action_)) {
        const double edgeLength = runsVertically(edge_) ? pad.height : pad.width;
        if (edgeLength <= 0) return false;
        travelMm_ += travel;
        out.kind = ActionCommand::Kind::Level;
        out.change = travelMm_ / edgeLength * edge.fullSwipePercent / 100.0;
        return true;
      }
      const double stepMm = edge.stepMm > 0 ? edge.stepMm : defaultStepMm(action_);
      if (isSmooth(action_)) {
        out.kind = ActionCommand::Kind::Scroll;
        out.change = travel / stepMm;
        return out.change != 0;
      }
      stepTravelMm_ += travel;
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
      if (gesture_ == 0) return false;
      const bool cancel = event.type == GestureEvent::Type::Cancel;
      out.gesture = gesture_;
      out.action = action_;
      out.edge = edge_;
      out.net = net_;
      if (isContinuous(action_)) {
        out.kind = cancel ? ActionCommand::Kind::CancelLevel : ActionCommand::Kind::EndLevel;
      } else {
        out.kind = ActionCommand::Kind::Finish;
        out.cancelled = cancel;
      }
      const bool any = action_ != Action::None;
      gesture_ = 0;
      action_ = Action::None;
      return any;
    }
  }
  return false;
}

}  // namespace touchi
