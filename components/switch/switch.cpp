#include "contact.h"

namespace {

using namespace ahs;

// Stays where it is put. Commands: "toggle", or "set" with value 1 or 0.
class Switch final : public Contact {
 public:
  explicit Switch(const ParamValues& p) : Contact(p), initial_(p.boolean("on")) {}

  void start(ComponentContext& context) override {
    Contact::start(context);
    set_closed(initial_);
  }
  void command(const ComponentCommand& c) override {
    if (c.name == "toggle") set_closed(!closed());
    if (c.name == "set") set_closed(c.value != 0);
  }

 private:
  const bool initial_;
};

}  // namespace

extern "C" AHS_EXPORT const ahs::ComponentType* ahs_get_component_plugin(void) {
  static const ahs::ComponentType type = [] {
    std::vector<ahs::ParamDesc> params = ahs::contact_params();
    params.push_back({"on", "Initially on", ahs::ParamType::Boolean, "false", false, 0, 0, {}});
    return ahs::ComponentType{ahs::kComponentApiVersion,
                              "switch",
                              "Switch",
                              params,
                              ahs::contact_ports,
                              ahs::ComponentFactory<Switch>::create,
                              ahs::ComponentFactory<Switch>::destroy};
  }();
  return &type;
}
