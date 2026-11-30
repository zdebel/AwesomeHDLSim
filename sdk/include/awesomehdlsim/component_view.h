// The visual side of a component: a second plugin, "ahs_view_<type>", that
// exports ahs_get_component_view(). Needs Qt; used from the GUI thread only.
#pragma once
#include <QPainter>
#include <QPalette>
#include <QPointF>
#include <QSizeF>

#include "awesomehdlsim/component.h"

namespace ahs {

inline constexpr std::uint32_t kComponentViewApiVersion = 3;

// Lets a view tell its simulation side what the user did.
class ComponentViewContext {
 public:
  virtual void send(const ComponentCommand& command) = 0;

 protected:
  ~ComponentViewContext() = default;
};

class ComponentView {
 public:
  virtual ~ComponentView() = default;
  // The area the view draws in, from (0, 0). Constant for the life of the view.
  virtual QSizeF size() const = 0;
  // `state` is empty while there is no simulation.
  virtual void paint(QPainter& painter, const QPalette& palette,
                     const ComponentState& state) = 0;
  // A mouse press at a point of the view. Return true to take the mouse: the
  // block is then not dragged, and release() follows.
  virtual bool press(const QPointF& /*at*/, const ComponentState& /*state*/,
                     ComponentViewContext& /*context*/) {
    return false;
  }
  // The mouse moved after press() returned true.
  virtual void drag(const QPointF& /*at*/, ComponentViewContext& /*context*/) {}
  virtual void release(ComponentViewContext& /*context*/) {}
  // The component has a new picture (null: none any more).
  virtual void set_frame(const ComponentFrame* /*frame*/) {}
};

struct ComponentViewType {
  std::uint32_t api_version;
  const char* type;  // the component type it shows
  ComponentView* (*create)(const ParamValues& params);
  void (*destroy)(ComponentView* view);
};

template <class T>
struct ComponentViewFactory {
  static ComponentView* create(const ParamValues& params) { return new T(params); }
  static void destroy(ComponentView* view) { delete view; }
};

}  // namespace ahs

extern "C" AHS_EXPORT const ahs::ComponentViewType* ahs_get_component_view(void);

// Defines the export of a view plugin.
#define AHS_COMPONENT_VIEW(TYPE_NAME, CLASS)                                  \
  extern "C" AHS_EXPORT const ahs::ComponentViewType* ahs_get_component_view( \
      void) {                                                                 \
    static const ahs::ComponentViewType type{                                 \
        ahs::kComponentViewApiVersion, TYPE_NAME,                             \
        ahs::ComponentViewFactory<CLASS>::create,                             \
        ahs::ComponentViewFactory<CLASS>::destroy};                           \
    return &type;                                                             \
  }
