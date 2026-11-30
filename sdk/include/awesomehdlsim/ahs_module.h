/* C ABI between AwesomeHDLSim and a compiled HDL module library. */
#pragma once
#include <stdint.h>

#define AHS_ABI_VERSION 1

#if defined(_WIN32)
  #define AHS_EXPORT __declspec(dllexport)
#else
  #define AHS_EXPORT __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum ahs_dir { AHS_IN = 0, AHS_OUT = 1, AHS_INOUT = 2 };

typedef struct {
  const char* name;
  uint32_t    width;     /* in bits */
  uint8_t     dir;       /* ahs_dir */
} ahs_port_desc;

/* Debug item kinds (signal, register, memory), used by viewers and the schematic. */
enum ahs_debug_kind { AHS_DBG_WIRE = 0, AHS_DBG_REG = 1, AHS_DBG_MEMORY = 2 };

typedef struct {
  const char* path;      /* hierarchical path relative to the instance, e.g. "cpu.regs" */
  uint8_t     kind;      /* ahs_debug_kind */
  uint32_t    width;     /* word width in bits */
  uint32_t    depth;     /* 1 for signals, number of words for memories */
  uint32_t*   data;      /* 32-bit chunks, little-endian within each word */
} ahs_debug_item;

/* The item and its path are only valid during the call; data stays valid
   until the instance is destroyed. */
typedef void (*ahs_debug_cb)(const ahs_debug_item* item, void* user);

typedef struct {
  uint32_t abi_version;
  const char* module_name;
  const char* param_signature;          /* e.g. "WIDTH=8,DEPTH=256" */
  uint32_t n_ports;
  const ahs_port_desc* ports;

  void*     (*create)(const char* inst_path);
  void      (*destroy)(void* inst);
  int       (*eval)(void* inst);        /* returns 1 if another delta cycle is needed */
  int       (*commit)(void* inst);      /* returns 1 if state changed */
  uint32_t* (*port_ptr)(void* inst, uint32_t port_idx);  /* port value buffer (32-bit chunks) */
  void      (*enum_debug)(void* inst, ahs_debug_cb cb, void* user);
  void      (*reset)(void* inst);
} ahs_module_vtable;

/* The only exported symbol of every module library. */
AHS_EXPORT const ahs_module_vtable* ahs_get_module(void);

#ifdef __cplusplus
}
#endif
