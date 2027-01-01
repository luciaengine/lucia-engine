# Scene collaboration preview

The relay supports private game directions, shared pen previews, pointers,
chat, and one-to-one calls. For Scene View pointers, open the same saved scene
and viewport mode. A pointer shows a position in the viewport. It has no depth.

To move an AI Board between computers, open the Private or Shared board and click
**Export**. Send the resulting `LucAiCanvas.graph` to the other computer. In its
AI Board, click **Import**, choose the file and confirm which board to replace.
Undo restores the previous board. Export includes reference images, pinned
reference versions, and generated image takes in PNG, JPEG, or WebP format.
Videos and other project assets retain their project-relative links. A portable
file can be up to 256 MiB. File transfer works offline.

Click **Start Session** to select the room permissions. Only **AI Board**
starts selected. Clear all permissions to share only participant presence.
The editor connects after confirmation. A new local session requires Node.js
(or `LUCIA_COLLAB_NODE`) and accepts connections only on this computer.

**Invite** creates a single-use link valid for five minutes. Select the permissions
for this guest. Check **Allow editing shared content** for an editor, or leave
it unchecked for a viewer. The relay checks these grants on each request.
Share the link privately. In another editor, copy the link, open **Start Session**,
enter a display name, choose the permissions to use and click **Join with copied invite**.
The browser companion uses the same invite for chat and calls. Each client needs its own invite.

**Participants** shows who is connected, including people with no Scene View cursor.
The host can remove a guest there. A removed guest needs another invite.
**Leave Session** disconnects a guest. **End Session** closes the room and
invalidates outstanding invites and active guest sessions.

For use across computers, run the relay bound to loopback behind a private
HTTPS reverse proxy. Set `LUCIA_COLLAB_HOST_TOKEN` to a new, randomly generated
secret of at least 32 bytes on the relay and the host editor. Never reuse an
old room token distributed to guests. Set `LUCIA_COLLAB_ROOM` to the room name,
`LUCIA_COLLAB_RELAY` to the HTTPS URL in the host editor and
`LUCIA_COLLAB_NAME` to its display name. Optionally set `LUCIA_COLLAB_STATE`
on the relay to a private directory for persisted content. Start the server with
`node Tools/SceneCollaboration/relay.mjs`. For an editor configured to join as a
guest, `LUCIA_COLLAB_TOKEN` accepts a single-use invite token. Keep credentials
outside project files. Use a separate relay, host credential and state directory per project.

Open the relay URL in the Web panel or a browser for chat. For voice and video,
use a browser with WebRTC and media permissions. Join the room, pick a
collaborator, and click **Start call**. The other person accepts the call. Each
person controls their own microphone and camera. Use **Share screen** to
choose the window or screen to share. For calls, the relay carries signaling only. The current call uses direct peer connectivity and provides no
TURN service.

The relay can also store revisioned Inspector-property, material-color, and
script-text operations in its room journal. The Editor cursor client does not
publish or apply these operations yet. The relay never executes script text.
Scene cameras and selections are not shared by this preview.

## Review a game together

1. Enable **Private game directions and replies** for the session and the guest.
2. To show the game, enable **Game View during Play**. The host shares up to one picture per second during Play.
3. To show pointers, enable **Scene and Game View pointers**. Each guest controls **Share my pointer** and **Show other pointers**.
4. Enable **Live pen previews with invited participants** if guests need to draw together.
5. Ask the guest to open the invite link. The guest can select **Watch game** or attach a picture or clip.

**Only on send** keeps the picture and strokes on the guest device until the guest
sends the direction. **Live pen** shares the base picture and strokes with the pen
group while the guest draws. The direction text stays private until the guest sends it.
Turning off live sharing cannot retract a picture another participant already saw.

The host receives the marked preview, stroke data, and input source.
A clip becomes six frames with timestamps. The guest can include an unmarked
copy for the host to keep with the strokes. Each new picture starts with this option off.

The host opens **Live Tuning > Team** to review a direction.
**Save note** keeps the direction, its preview, and submitted strokes with the project state.
**Draft in AI** saves the direction in local history and opens a draft for review.
The draft uses the marked preview. The host must send the draft to share it with the provider.
The guest receives only the private reply the host sends.
The project history does not record a live drawing just because someone viewed it.

## AI Board

Open the same project in each editor and connect both editors to its room.
Open **AI Board** and select **Shared** to join the room’s board.
**Private** opens the existing project graph. Switching to Shared keeps private nodes,
prompts, and references off the relay. The local shared canvas is available offline and persists across local hosting sessions.
Boards from other rooms have separate local files. The toolbar shows when the board is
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
