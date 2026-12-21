#ifndef XYF_SHARED_CONST_HPP
#define XYF_SHARED_CONST_HPP
// A header's namespace-scope constant (a path, a schema, a digest): one copy among the C++17 units that use it (an
// inline variable), a copy per unit elsewhere (the device's gnu++11 modules: static). The USB service's units build as
// C++17 (USB_MENU_FLAGS), so its 28 units share one copy of each.
#if __cplusplus >= 201703L
#define XYF_SHARED_CONST inline constexpr
#else
#define XYF_SHARED_CONST static constexpr
#endif
#endif
