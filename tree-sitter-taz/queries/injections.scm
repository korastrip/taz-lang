; String interpolation `"…{expr}…"` is parsed natively by the Taz grammar
; (see the `interpolation` node), so it needs no injection: its expressions are
; highlighted by highlights.scm like any other code.
;
; C code only appears behind `@impc "header.h"`, as a header name, never
; inline, so there is nothing to inject for C either.
