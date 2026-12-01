//! Zed extension for Taz: starts `taz lsp`, which reports the diagnostics of
//! `taz check` while you type.
//!
//! The `taz` binary is looked up in the worktree's PATH. To use another one,
//! set it in Zed's settings:
//!
//! ```json
//! { "lsp": { "taz": { "binary": { "path": "/path/to/taz" } } } }
//! ```

use zed_extension_api::{self as zed, settings::LspSettings, LanguageServerId, Result};

struct TazExtension;

impl zed::Extension for TazExtension {
    fn new() -> Self {
        TazExtension
    }

    fn language_server_command(
        &mut self,
        server_id: &LanguageServerId,
        worktree: &zed::Worktree,
    ) -> Result<zed::Command> {
        let binary = LspSettings::for_worktree(server_id.as_ref(), worktree)
            .ok()
            .and_then(|settings| settings.binary);
        let configured = binary.as_ref().and_then(|b| b.path.clone());
        let command = match configured {
            Some(path) => path,
            None => worktree.which("taz").ok_or_else(|| {
                "taz not found in PATH: build it from https://github.com/korastrip/taz-lang \
                 (make, then copy build/taz into your PATH), or set lsp.taz.binary.path"
                    .to_string()
            })?,
        };
        let mut args = vec!["lsp".to_string()];
        if let Some(extra) = binary.and_then(|b| b.arguments) {
            args.extend(extra);
        }
        Ok(zed::Command {
            command,
            args,
            env: worktree.shell_env(),
        })
    }
}

zed::register_extension!(TazExtension);
