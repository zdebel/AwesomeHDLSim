// Shared library for the loader tests; the macro selects what is wrong with it.
#include "fake_modules.h"

#if defined(FAKE_GOOD)
extern "C" AHS_EXPORT const ahs_module_vtable* ahs_get_module(void) {
  return fake::Module<fake::Buffer>::vtable();
}
#elif defined(FAKE_OLD_ABI)
extern "C" AHS_EXPORT const ahs_module_vtable* ahs_get_module(void) {
  static ahs_module_vtable table = *fake::Module<fake::Buffer>::vtable();
  table.abi_version = AHS_ABI_VERSION - 1;
  return &table;
}
#else
extern "C" AHS_EXPORT int unrelated_symbol(void) { return 0; }
#endif
