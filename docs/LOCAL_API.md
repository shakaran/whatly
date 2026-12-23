# Local API

An HTTP endpoint for scripts and automations on your own computer. It is off by
default. Turn it on in *Settings → Local API & Cloud webhooks* and
set a bearer token.

It listens only on `127.0.0.1` (port 8590 unless you change it), and every
request needs the token:

    curl -H "Authorization: Bearer $TOKEN" http://127.0.0.1:8590/...

| Request | What it does | Permission |
|---|---|---|
| `POST /send` | Sends a message, **without asking you** | the token |
| `GET /chats`, `GET /messages` | Reads your chats, see [MCP.md](MCP.md) | *Let AI clients read your chats* |
| `POST /proposals` | Proposes a message that you accept or not | *Let AI clients propose messages* |
| `GET /events` | Reports each message as it arrives | *Tell other programs about new messages* |

While Whatly is locked, all of them except `/send` are refused with `423`.

## Events

`GET /events` stays open and writes one
[server-sent event](https://html.spec.whatwg.org/multipage/server-sent-events.html)
per message:

    curl -N -H "Authorization: Bearer $TOKEN" http://127.0.0.1:8590/events

    : connected

    event: message
    id: 3EB0C767D26A1B2C3D4E
    data: {"account":"Work","chat":"Team","chatId":"123@g.us","from":"Ana",
           "group":true,"id":"3EB0C767D26A1B2C3D4E","text":"Lunch?",
           "time":"2026-12-24T12:30:00.000Z","type":"chat"}

(`data` is a single line; it is split here to fit.)

- `type` is WhatsApp's own: `chat` for text, `image`, `video`, `ptt` for a voice
  note, `document` and so on. For those, `text` is the caption. Files are not
  included.
- Your own messages, status posts, channels, reactions, notices and locked chats
  are not reported.
- It covers every account that is loaded. One that was unloaded to save memory
  reports nothing until you open it.
- No chat is opened or marked as read.
- A line that starts with `:` arrives every 25 seconds, to show that the
  connection is alive.
- Nothing is stored. What arrives while nobody is connected, or while Whatly is
  locked, is not reported later. Locking closes the connection.
- Up to 8 programs can listen at once.

For example, a desktop notification for one chat:

    curl -sN -H "Authorization: Bearer $TOKEN" http://127.0.0.1:8590/events |
      sed -un 's/^data: //p' |
      jq --unbuffered -r 'select(.chat == "Alerts") | .text' |
      while read -r line; do notify-send "Alerts" "$line"; done

## Risks

- Whoever has the token can send as you and, with the permissions above, read
  what other people write to you. Give it only to programs you trust.
- Text in a message is written by other people. Do not run it as a command or
  put it in one without quoting it.
- It relies on WhatsApp Web's page. A change by WhatsApp can break it until
  Whatly is updated, and automating WhatsApp Web may go against its terms.
