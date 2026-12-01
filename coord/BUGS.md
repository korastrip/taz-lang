# Bugs

Format: `- [ ] (owner) file/test: description` — fixer flips to `[x]` and adds a short note.
- [ ] (compiler) bench/lists: 1.5x rust-ck (was 1.7x; builtin instantiations are now static inline in tz_runtime.h). What remains: for `[int]`, `l->len` and `l->data[i]` are both int64_t, so after each store the bounds check reloads `len` (possible aliasing). Idea: copy `data`/`len` into locals in loops that do not push/pop.
- [x] (compiler) bench/strings: 1.4x rust-ck. Each interpolation built a strbuf then copied it into a new string. Fixed: the strbuf is allocated as a string object and handed over (1.25x rust-ck now).
