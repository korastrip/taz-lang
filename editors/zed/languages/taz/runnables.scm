; `fn main()` (not a method) gets a run button, tagged `taz-main`.
(
  (function_declaration
    !receiver
    name: (identifier) @run @_name
    (#eq? @_name "main")) @_taz_main
  (#set! tag taz-main)
)
