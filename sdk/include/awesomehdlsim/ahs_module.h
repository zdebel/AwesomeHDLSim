/* C ABI between AwesomeHDLSim and a compiled HDL module library. */
#pragma once
#include <stdint.h>

#define AHS_ABI_VERSION 4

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

/* All value buffers are arrays of 32-bit chunks, least significant chunk first.
   A value of width W occupies (W + 31) / 32 chunks and its unused upper bits are 0.
   The writer of a buffer must keep them 0. (Debug items may say otherwise: word_bytes.) */

/* Debug item kinds (signal, register, memory), used by viewers and the schematic. */
enum ahs_debug_kind { AHS_DBG_WIRE = 0, AHS_DBG_REG = 1, AHS_DBG_MEMORY = 2 };

typedef struct {
  const char* path;        /* hierarchical path relative to the instance, e.g. "cpu.regs" */
  uint8_t     kind;        /* ahs_debug_kind */
  uint32_t    width;       /* word width in bits */
  uint32_t    depth;       /* 1 for signals, number of words for memories */
  uint32_t*   data;        /* depth words, each (width + 31) / 32 chunks */
  /* A signal may be reported in several parts with the same path. This part holds
     bits [lsb_offset + width - 1 : lsb_offset] of it, starting at bit 0 of data. */
  uint32_t    lsb_offset;
  uint32_t    first_index; /* HDL address of the first memory word */
  /* How the words of data are stored: this many bytes each, least significant byte first,
     the bits above width 0. 0 means 32-bit chunks, (width + 31) / 32 of them, as for ports.
     A model made by Verilator keeps a word of 8 bits in 1 byte, of 16 bits in 2, and so on. */
  uint32_t    word_bytes;
} ahs_debug_item;

/* The item and its path are only valid during the call; data stays valid
   until the instance is reset or destroyed. */
typedef void (*ahs_debug_cb)(const ahs_debug_item* item, void* user);

/* Output of the design: $display and friends, and failed assertions. */
enum ahs_message_kind { AHS_MSG_PRINT = 0, AHS_MSG_ASSERTION = 1 };

/* The text is only valid during the call. */
typedef void (*ahs_message_cb)(int kind, const char* text, void* user);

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
  /* Back to the initial state. Pointers from port_ptr stay valid, data pointers
     from enum_debug do not. */
  void      (*reset)(void* inst);
  /* Some debug values are computed on demand. Call this after the instance has
     changed and before reading data obtained from enum_debug. */
  void      (*refresh_debug)(void* inst);
  /* Where messages go; with a null callback they are written to stderr. They are
     delivered by commit(), once, for the values of the last eval() before it. A
     failed assertion is reported and does not stop the simulation. */
  void      (*set_message_handler)(void* inst, ahs_message_cb cb, void* user);
} ahs_module_vtable;

/* The only exported symbol of every module library. */
AHS_EXPORT const ahs_module_vtable* ahs_get_module(void);

#ifdef __cplusplus
}
#endif
