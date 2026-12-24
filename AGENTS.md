# For the AI that works in this folder

- **The user's own settings are in `gateway.json`, in the root of this folder.** A file search may not
  list it, because this folder has more than 100 files: open it by that path. `examples/gateway/gateway.json`
  is an example for a pump, not the user's machine. If there is no file in the root, ask for it; only an HMI
  that runs a SKTool project has none.
- **A web dashboard**: read `docs/mqtt.md`, "A dashboard for it", before you write, and follow it.
- **Anything that reaches an HMI**: load the skill `samkoon-hmi` first. The HMI's warranty ends the moment
  this technique is used on it.
