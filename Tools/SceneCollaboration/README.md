# Scene collaboration preview

The relay supports a private room with live Scene View cursors, text chat, and
one-to-one WebRTC call signaling. Collaborators must open the same saved scene
path and viewport mode to see each other's cursor. A cursor represents the
pointer's position within that viewport. It does not represent a picked world
position.

Click **Start Session** in the toolbar. If a hosted relay is configured, the
editor connects to that room. Otherwise it starts a private loopback relay with
a random invite token and a free port. Click **Invite** when it becomes
available. Local invites work on the same computer. Click **End Session** to
stop the local relay. For local sessions, install Node.js or set
`LUCIA_COLLAB_NODE` to the Node executable.

To run a relay independently, start it on loopback with a random invite token:

```sh
export LUCIA_COLLAB_ROOM=studio
export LUCIA_COLLAB_TOKEN="$(openssl rand -hex 32)"
export LUCIA_COLLAB_STATE=/absolute/path/to/private-room-state
node Tools/SceneCollaboration/relay.mjs
```

For other machines, serve the relay through a private HTTPS endpoint. Give the
invite privately. Once your editor connects, click **Invite** in the top toolbar
to copy a link that only asks guests for their display name. The link grants room
access. Use a separate relay and token for each project.
Keep the token out of project files. Run the Editor with these environment
variables to show collaboration cursors:

```sh
export LUCIA_COLLAB_RELAY=http://127.0.0.1:8746
export LUCIA_COLLAB_ROOM=studio
export LUCIA_COLLAB_NAME="Alice"
# Set LUCIA_COLLAB_TOKEN to the room's invite token.
```

Open the relay URL in the Web panel or a browser for chat. For voice and video,
use a browser with WebRTC and media permissions. Join the room, pick a
collaborator, and click **Start call**. The other person accepts the call. Each
person can turn their mic and camera on or off independently. The relay carries
signaling only. The current call uses direct peer connectivity and provides no
TURN service.

The relay can also store revisioned Inspector-property, material-color, and
script-text operations in its room journal. The Editor cursor client does not
publish or apply these operations yet. The relay never executes script text.
Scene cameras and selections are not shared by this preview.

## AI Board

Open the same project in each editor and connect both editors to its room.
Open **AI Board** to join the shared board. The toolbar shows when the board is
live. Use the same relay version as the editor.

Changes to nodes, wires, frames, prompts, and takes propagate through the room.
The editor shares completed images and compact H.264 video previews produced by
AI Board. Video previews use FFmpeg on the generating editor and are capped at
8 MiB. The generating editor keeps the original. Select **Share Original** to
make the original available, then **Download Original** on a receiving editor
to play its full-resolution copy. Receiving editors do not need the generator
or its plugins.

PNG, JPEG, and WebP files on **Reference Image** nodes sync automatically.
The author can replace an image at the same project path during a session
or while the editor is closed. Sync the source once with the current editor
to record its version. The next time the author joins the same room, the
editor publishes any replacement from that project. Local sync state lives
under `.Editor/AIReferenceSync`.
The room keeps the earlier versions. If two edits start from the same
reference, the first complete edit becomes the shared version. The other
edit is saved as an alternative. The Reference Image Inspector shows thumbnails
with the contributor's room name and the time the relay saved each version.
Open **Compare versions** to inspect two images side by side, then select
**Use this version** to pin the chosen image on the board. Choose
**Follow shared version** to use the room's current image again. Version
selection supports undo and redo. Older versions without a recorded author
show **Unknown author**.
Editors cache the shared version under `Assets/LucAI/SharedReferences` and
use it for previews and generation. This leaves their project originals intact.
Each reference can be up to 32 MiB and 8192 pixels on either side.
Other project assets are managed by the project checkout.
Provider credentials and clip generation stay on the editor that runs a task.

Independent edits merge, including takes generated on the same node. When
two edits conflict on another field, the editor keeps the room revision and
saves the previous local graph to a
`.Editor/LucAiCanvas-conflict-*.graph` recovery file. Undo and redo replay the
local edit against the current board. They leave unrelated peer edits intact.

A hosted relay with `LUCIA_COLLAB_STATE` keeps the current board and generated
media across restarts. An editor-managed local relay keeps its room until the
session ends. The editors keep their saved project files.

Run the two-client relay checks with:

```sh
node --test Tools/SceneCollaboration/relay.test.mjs
```
