#ifndef XYF_SHARED_CONST_HPP
#define XYF_SHARED_CONST_HPP
// A header's namespace-scope constant (a path, a schema, a digest, a table): one copy in the image however many units
// use it. A text is a `const char*` (the linker keeps one copy of equal texts), an array only where its size is used.
#define XYF_SHARED_CONST inline constexpr
#endif
