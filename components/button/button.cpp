#include "contact.h"

namespace {

using namespace ahs;

// Closed while held. Commands: "press" with value 1 (down) or 0 (up).
class Button final : public Contact {
 public:
  using Contact::Contact;
  void command(const ComponentCommand& c) override {
    if (c.name == "press") set_closed(c.value != 0);
  }
};

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  static const ahs::ComponentType type{ahs::kComponentApiVersion,
                                       "button",
                                       "Push button",
                                       ahs::contact_params(),
                                       ahs::contact_ports,
                                       ahs::ComponentFactory<Button>::create,
                                       ahs::ComponentFactory<Button>::destroy};
  return &type;
}
