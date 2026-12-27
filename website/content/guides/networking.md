## ENet multiplayer

### Start a local host

Let the OS pick a port. The default server listens on the loopback address, so the client can run on the same machine.

```blit
import net

server := net.server(peers = 2)
print(net.port(server))
free(server)
```

### Inspect a new connection

Starting a connection returns immediately. The peer exists while its state is still `CONNECTING`.

```blit
import net

server := net.server(peers = 1)
client := net.client()
peer := net.connect(client, "127.0.0.1", net.port(server))
status := net.stats(peer)
print(status.state)
free(status)
free(client)
free(server)
```

### Send a ready message

Send after the client connects. Service both hosts to deliver the message to the server.

```blit
import net

server := net.server(peers = 1)
client := net.client()
peer := net.connect(client, "127.0.0.1", net.port(server))
fn ready(p : net_peer, data : int)
    net.send(p, "Ready")
end
fn receive(p : net_peer, channel : int,
           value : any, reliable : bool)
    print(value)
end
net.connected(client).connect(ready)
net.received(server).connect(receive)
for i in 20 then
    net.poll(client, timeout = 0.005)
    net.poll(server, timeout = 0.005)
end
free(client)
free(server)
```

## Remote procedure calls

### Register a handler

Give the host a named function. The first parameter identifies the caller. Additional parameters come from the argument list.

```blit
import net
import rpc

host := net.server()
fn double_score(peer : net_peer, n : int) -> int
    return n * 2
end
rpc.register(host, "double_score", double_score)
print(net.port(host))
free(host)
```

### Send a notification

This loopback client sends a score without waiting for a reply. The server prints 12.

```blit
import net
import rpc

server := net.server(peers = 1)
client := net.client()
peer := net.connect(client, "127.0.0.1", net.port(server))
fn score(p : net_peer, n : int)
    print(n)
end
fn ready(p : net_peer, data : int)
    args := [12]
    rpc.notify(p, "score", args)
    free(args)
end
rpc.register(server, "score", score)
net.connected(client).connect(ready)
for i in 20 then
    net.poll(client, timeout = 0.005)
    net.poll(server, timeout = 0.005)
end
free(client)
free(server)
```

### Wait for a reply

The polling coroutine keeps both hosts moving while the caller waits for 24. The connection loop has a time limit.

```blit
import net
import rpc
import time

server := net.server(peers = 1)
client := net.client()
peer := net.connect(client, "127.0.0.1", net.port(server))
fn double_score(p : net_peer, n : int) -> int
    return n * 2
end
rpc.register(server, "double_score", double_score)
running := true
fn pump()
    for running then
        net.poll(client)
        net.poll(server)
        await time.wait(0.002)
    end
end
pump()
for i in 100 then
    info := net.stats(peer)
    ready := info.connected
    free(info)
    if ready then break end
    await time.wait(0.005)
end
args := [12]
print(await rpc.call(peer, "double_score", args))
running = false
free(args)
free(client)
free(server)
```

## TCP and UDP

### Choose a local TCP port

Read the port assigned to the listener. The returned address is a separate dictionary.

```blit
import tcp
import socket

listener := tcp.listen(0, "127.0.0.1")
endpoint := socket.local_address(listener)
print(endpoint.port)
free(endpoint)
free(listener)
```

### Accept a connection

Open both ends in one script. Accept can return nil until the pending connection is ready.

```blit
import tcp
import socket
import time

address := "127.0.0.1"
listener := tcp.listen(0, address)
local := socket.local_address(listener)
client := tcp.connect(address, local.port)
for i in 100 then
    incoming := tcp.accept(listener)
    if incoming != nil then
        print("Accepted")
        free(incoming)
        break
    end
    await time.wait(0.005)
end
free(local)
free(client)
free(listener)
```

### Identify a connected peer

Use the listener's local port to connect on the same machine. Once a stream
has been accepted, its peer address identifies the other endpoint. Both
address results are owned dictionaries. A peer address is only available
for a connected stream.

```blit
import tcp
import socket
import time

listener := tcp.listen(0, "127.0.0.1")
local := socket.local_address(listener)
client := tcp.connect("127.0.0.1", local.port)
accepted := false
for i in 100 then
    incoming := tcp.accept(listener)
    if incoming != nil then
        peer := socket.peer_address(incoming)
        assert(peer.port > 0)
        print(peer.address)
        free(peer)
        free(incoming)
        accepted = true
        break
    end
    await time.wait(0.005)
end
assert(accepted)
free(client)
free(local)
free(listener)
```

### Send a UDP datagram

Send a four-byte word between two local sockets. Unlike a stream, each receive reads one datagram.

```blit
import udp
import socket
import time

a := udp.bind(0, "127.0.0.1")
b := udp.bind(0, "127.0.0.1")
target := socket.local_address(b)
udp.send(a, "127.0.0.1", target.port, "ping")
for i in 100 then
    packet := udp.receive(b)
    if packet != nil then
        print(count(packet.bytes))
        free(packet)
        break
    end
    await time.wait(0.005)
end
free(target)
free(a)
free(b)
```

## HTTP and WebSockets

### Start a local HTTP server

In a scratch folder containing `main.bl`, run this in a separate terminal. Keep it open for the next block.

```sh
python3 -m http.server 8000 --bind 127.0.0.1
```

### Read a response

Save this as `main.bl`. The server returns the file itself. A successful request prints 200 and its size in bytes.

```blit
import http
import time

url := "http://127.0.0.1:8000/main.bl"
request := http.start(url, timeout = 3)
reply : any = http.poll(request)
for reply == nil then
    await time.wait(0.01)
    reply = http.poll(request)
end
print(reply.status, count(reply.body))
free(reply)
free(request)
```

### Start a WebSocket echo server

For this separate example, use Python 3 with `websockets==15.0.1` installed. Save as `echo.py` and run `python3 echo.py` in another terminal.

```python echo.py
from websockets.sync.server import serve

def echo(connection):
    for message in connection:
        connection.send(message)

with serve(echo, "127.0.0.1", 8765) as server:
    server.serve_forever()
```

### Exchange a message

Wait for the connection to open, then send a word and read its echo. Stop the servers with Ctrl+C when finished.

```blit
import ws
import time

link := ws.open("ws://127.0.0.1:8765", timeout = 3)
for ws.status(link) == ws.state.CONNECTING then
    await time.wait(0.01)
end
if ws.status(link) == ws.state.OPEN then
    ws.send(link, "ready")
    for i in 100 then
        msg := ws.receive(link)
        if msg != nil then
            print(msg.data)
            free(msg)
            break
        end
        await time.wait(0.01)
    end
    ws.close(link)
end
free(link)
```

## Steamworks

### Keep local play available

The optional bridge and a licensed app are required for live services. Handle an unavailable client so the rest of your game can still start.

```blit
import steam

try
    steam.init()
    print("Steam initialized")
catch reason
    print("Playing offline")
end
steam.shutdown()
```

### Check overlay readiness

Poll once before reading the overlay flag. A false result at startup can change later.

```blit
import steam

try
    steam.init()
    steam.poll()
    print(steam.overlay_ready())
catch reason
    print(reason)
end
steam.shutdown()
```

### Check an achievement

Replace `FIRST_LEVEL` with an achievement name from your app. This query reads its status without unlocking it.

```blit
import steam

try
    steam.init()
    print(steam.achieved("FIRST_LEVEL"))
catch reason
    print(reason)
end
steam.shutdown()
```


### Find multiplayer lobbies

In an app configured for Steam lobbies, use an asynchronous search to populate
a join menu. Poll callbacks while waiting and impose a deadline so the menu
can recover if the request stalls. The result is an owned array of lobby IDs.
A lobby identifies players and metadata. Use your existing game transport for
the actual match.

```blit
import steam
import time

try
    steam.init()
    ticket := steam.lobby_find(limit = 8)
    lobbies : any = nil
    for i in 100 then
        steam.poll()
        lobbies = steam.result(ticket)
        if lobbies != nil then break end
        await time.wait(0.05)
    end
    if lobbies == nil then
        steam.cancel(ticket)
        print("Search timed out")
    else
        print(count(lobbies))
        free(lobbies)
    end
catch reason
    print("Lobby search unavailable")
end
steam.shutdown()
```

### Look up a leaderboard

Use the name of a leaderboard that exists in your app. Resolve its handle
before displaying rankings or submitting a score. A completed lookup can
have `found = false`. Cancel the ticket on timeout and release a completed
result after reading it.

```blit
import steam
import time

try
    steam.init()
    ticket := steam.leaderboard("HighScores")
    result : any = nil
    for i in 100 then
        steam.poll()
        result = steam.result(ticket)
        if result != nil then break end
        await time.wait(0.05)
    end
    if result == nil then
        steam.cancel(ticket)
    else
        print(result.found)
        if result.found then print(result.id) end
        free(result)
    end
catch reason
    print("Leaderboard unavailable")
end
steam.shutdown()
```

### Read an optional cloud save

Use the same binary format for local and Cloud saves. A missing Cloud file
returns nil, which lets the game continue with its local save or a new game.
Free the returned packed buffer after inspecting or decoding it. This
example only reads data.

```blit
import steam

try
    steam.init()
    saved := steam.cloud_read("run.bls")
    if saved != nil then
        print(count(saved))
        free(saved)
    else
        print("No cloud save")
    end
catch reason
    print("Use local save")
end
steam.shutdown()
```

### Inspect installed workshop content

Check the subscribed item IDs and use them to populate an add-on menu.
An installed Workshop item can supply an XPack. Apply the normal XPack
mounting and script permission rules when the player selects the pack.

```blit
import steam

try
    steam.init()
    items := steam.workshop_items()
    for item in items then
        print(item)
    end
    free(items)
catch reason
    print("Workshop unavailable")
end
steam.shutdown()
```
