"""python3 -m unittest discover -s tests (from the server directory)."""

import asyncio
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), ".."))

from aiohttp.test_utils import AioHTTPTestCase  # noqa: E402

from nokturn_server import app as app_module  # noqa: E402
from nokturn_server import rooms as rooms_module  # noqa: E402
from nokturn_server.app import Config, create_app  # noqa: E402
from nokturn_server.rooms import Room, RoomError  # noqa: E402

YT = {"id": "yt:dQw4w9WgXcQ", "source": "youtube", "path": "dQw4w9WgXcQ", "title": "Track one",
      "artist": "Artist", "duration": 200, "cover": "https://i.ytimg.com/vi/x/hq.jpg"}
YT2 = {"id": "yt:aaaaaaaaaaa", "source": "youtube", "path": "aaaaaaaaaaa", "title": "Track two",
       "artist": "Artist", "duration": 180}
SC = {"id": "sc:123456", "source": "soundcloud", "path": "https://soundcloud.com/a/b", "title": "Track three",
      "duration": 100}
LOCAL = {"id": "/music/a.flac", "source": "local", "path": "/music/a.flac", "title": "Local"}


class ServerTest(AioHTTPTestCase):
    async def get_application(self):
        self.tmp = tempfile.TemporaryDirectory()
        return create_app(Config(os.path.join(self.tmp.name, "test.db"), "https://nokturn.example"))

    async def asyncTearDown(self):
        await super().asyncTearDown()
        self.tmp.cleanup()

    async def register(self, name="Ala"):
        r = await self.client.post("/api/v1/register", json={"name": name})
        self.assertEqual(r.status, 200)
        data = await r.json()
        return data["token"], data["user"]

    def auth(self, token):
        return {"Authorization": "Bearer " + token}

    async def ws(self, token):
        ws = await self.client.ws_connect("/api/v1/ws", headers=self.auth(token))
        hello = await ws.receive_json(timeout=2)
        self.assertEqual(hello["type"], "hello")
        return ws

    async def next_of(self, ws, kind):
        while True:
            msg = await ws.receive_json(timeout=2)
            if msg["type"] == kind:
                return msg

    async def room_where(self, ws, condition):
        while True:
            room = (await self.next_of(ws, "room"))["room"]
            if condition(room):
                return room

    # ---- profiles ---------------------------------------------------------

    async def test_profile_picture_and_name(self):
        a, user_a = await self.register("Ala")
        b, _ = await self.register("Bob")
        self.assertEqual(user_a["avatar"], 0)
        r = await self.client.post("/api/v1/playlists", json={"name": "Ours", "tracks": [YT]}, headers=self.auth(a))
        p = await r.json()
        await self.client.post(f"/api/v1/playlists/{p['id']}/join", headers=self.auth(b))
        wa, wb = await self.ws(a), await self.ws(b)
        await wa.send_json({"type": "room.create", "name": "Friday", "mode": "open"})
        code = (await self.next_of(wa, "room"))["room"]["code"]
        await wb.send_json({"type": "room.join", "code": code})
        await self.next_of(wb, "room")

        # a picture: the room and the playlist show it, and it's served at an address with its version
        jpeg = b"\xff\xd8\xff\xe0" + b"x" * 100
        r = await self.client.put("/api/v1/me/avatar", data=jpeg, headers=self.auth(a))
        self.assertEqual(r.status, 200)
        version = (await r.json())["user"]["avatar"]
        self.assertGreater(version, 0)
        room = await self.room_where(wb, lambda room: any(m["avatar"] == version for m in room["members"]))
        self.assertEqual([m["name"] for m in room["members"] if m["avatar"]], ["Ala"])
        self.assertEqual((await self.next_of(wb, "playlist"))["id"], p["id"])
        got = await (await self.client.get(f"/api/v1/playlists/{p['id']}", headers=self.auth(b))).json()
        self.assertEqual(got["owner"]["avatar"], version)
        self.assertEqual([m["avatar"] for m in got["members"]], [version, 0])
        r = await self.client.get(f"/api/v1/users/{user_a['id']}/avatar?v={version}")
        self.assertEqual((r.status, r.content_type, await r.read()), (200, "image/jpeg", jpeg))
        self.assertIn("immutable", r.headers["Cache-Control"])
        me = await (await self.client.get("/api/v1/me", headers=self.auth(a))).json()
        self.assertEqual(me["user"]["avatar"], version)

        # a new name reaches the room and the playlist too
        r = await self.client.patch("/api/v1/me", json={"name": "Ala K."}, headers=self.auth(a))
        self.assertEqual((await r.json())["user"]["name"], "Ala K.")
        room = await self.room_where(wb, lambda room: any(m["name"] == "Ala K." for m in room["members"]))
        self.assertEqual(room["members"][0]["avatar"], version)
        got = await (await self.client.get(f"/api/v1/playlists/{p['id']}", headers=self.auth(b))).json()
        self.assertEqual(got["owner"]["name"], "Ala K.")

        # only pictures, not too large; removing it
        r = await self.client.put("/api/v1/me/avatar", data=b"<svg/>", headers=self.auth(a))
        self.assertEqual((await r.json())["error"], "bad_image")
        r = await self.client.put("/api/v1/me/avatar", data=jpeg + b"x" * 256 * 1024, headers=self.auth(a))
        self.assertEqual(r.status, 413)
        r = await self.client.delete("/api/v1/me/avatar", headers=self.auth(a))
        self.assertEqual((await r.json())["user"]["avatar"], 0)
        await self.room_where(wb, lambda room: all(m["avatar"] == 0 for m in room["members"]))
        self.assertEqual((await self.client.get(f"/api/v1/users/{user_a['id']}/avatar")).status, 404)
        await wa.close()
        await wb.close()

        # a connection opened after the picture was set brings it into the room it makes
        r = await self.client.put("/api/v1/me/avatar", data=jpeg, headers=self.auth(b))
        version = (await r.json())["user"]["avatar"]
        wb = await self.ws(b)
        await wb.send_json({"type": "room.create", "name": "Later", "mode": "open"})
        room = (await self.next_of(wb, "room"))["room"]
        self.assertEqual(room["members"][0]["avatar"], version)
        await wb.close()

    # ---- playlist covers ------------------------------------------------

    async def test_playlist_cover(self):
        a, _ = await self.register("Ala")
        b, _ = await self.register("Bob")
        c, _ = await self.register("Cyd")
        r = await self.client.post("/api/v1/playlists", json={"name": "Ours", "tracks": [YT]}, headers=self.auth(a))
        p = await r.json()
        self.assertEqual(p["cover"], "")
        await self.client.post(f"/api/v1/playlists/{p['id']}/join", headers=self.auth(b))
        ws = await self.ws(a)
        jpeg = b"\xff\xd8\xff\xe0" + b"x" * 100
        # a member sets it; everyone in the playlist sees it, the owner hears of the change
        r = await self.client.put(f"/api/v1/playlists/{p['id']}/cover", data=jpeg, headers=self.auth(b))
        self.assertEqual(r.status, 200)
        url = (await r.json())["cover"]
        self.assertTrue(url.startswith(f"https://nokturn.example/api/v1/playlists/{p['id']}/cover?v="))
        self.assertEqual((await self.next_of(ws, "playlist"))["id"], p["id"])
        got = await (await self.client.get(f"/api/v1/playlists/{p['id']}", headers=self.auth(a))).json()
        self.assertEqual(got["cover"], url)
        r = await self.client.get(url.replace("https://nokturn.example", ""))
        self.assertEqual((r.status, r.content_type, await r.read()), (200, "image/jpeg", jpeg))
        self.assertIn("immutable", r.headers["Cache-Control"])
        # a newer picture is a new address
        r = await self.client.put(f"/api/v1/playlists/{p['id']}/cover", data=b"\x89PNG\r\n\x1a\n" + b"y" * 10, headers=self.auth(a))
        self.assertNotEqual((await r.json())["cover"], url)
        # only members, only pictures, not too large
        r = await self.client.put(f"/api/v1/playlists/{p['id']}/cover", data=jpeg, headers=self.auth(c))
        self.assertEqual(r.status, 403)
        r = await self.client.put(f"/api/v1/playlists/{p['id']}/cover", data=b"<svg/>", headers=self.auth(a))
        self.assertEqual((await r.json())["error"], "bad_image")
        r = await self.client.put(f"/api/v1/playlists/{p['id']}/cover", data=jpeg + b"x" * 400 * 1024, headers=self.auth(a))
        self.assertEqual(r.status, 413)
        # removed: back to the tracks' covers
        r = await self.client.delete(f"/api/v1/playlists/{p['id']}/cover", headers=self.auth(b))
        self.assertEqual((await r.json())["cover"], "")
        self.assertEqual((await self.client.get(f"/api/v1/playlists/{p['id']}/cover")).status, 404)
        await ws.close()

    # ---- accounts -------------------------------------------------------

    async def test_login_and_devices(self):
        # an account made on a device gets a login and a password
        a, user = await self.register("Ala")
        self.assertIsNone((await (await self.client.get("/api/v1/me", headers=self.auth(a))).json())["user"]["login"])
        self.assertEqual((await self.client.post("/api/v1/account/logout", headers=self.auth(a))).status, 409)
        r = await self.client.post("/api/v1/account", json={"login": "x", "password": "longenough"}, headers=self.auth(a))
        self.assertEqual((await r.json())["error"], "bad_login")
        r = await self.client.post("/api/v1/account", json={"login": "ala", "password": "short"}, headers=self.auth(a))
        self.assertEqual((await r.json())["error"], "bad_password")
        r = await self.client.post("/api/v1/account", json={"login": "Ala.K", "password": "correct horse"},
                                   headers={**self.auth(a), "X-Nokturn-Device": "Nokturn · PC"})
        self.assertEqual(r.status, 200)
        data = await r.json()
        self.assertEqual(data["user"], {"id": user["id"], "name": "Ala", "login": "ala.k"})
        recovery = data["recovery"]
        self.assertRegex(recovery, r"^[A-Z2-9]{4}(-[A-Z2-9]{4}){4}$")
        r = await self.client.post("/api/v1/account", json={"login": "ala.k", "password": "correct horse"})
        self.assertEqual((await r.json())["error"], "login_taken")

        # another device signs in
        r = await self.client.post("/api/v1/account/login", json={"login": "ala.k", "password": "wrong password"})
        self.assertEqual((await r.json())["error"], "bad_login")
        r = await self.client.post("/api/v1/account/login", json={"login": "nobody", "password": "wrong password"})
        self.assertEqual((await r.json())["error"], "bad_login")
        r = await self.client.post("/api/v1/account/login", json={"login": "ALA.K", "password": "correct horse"},
                                   headers={"X-Nokturn-Device": "Nokturn · laptop"})
        self.assertEqual(r.status, 200)
        b = (await r.json())["token"]
        devices = (await (await self.client.get("/api/v1/account/devices", headers=self.auth(b))).json())["devices"]
        self.assertEqual(sorted(d["name"] for d in devices), ["Nokturn · PC", "Nokturn · laptop"])
        self.assertEqual([d["name"] for d in devices if d["current"]], ["Nokturn · laptop"])

        # the laptop signs the PC out; the PC's socket closes and its token stops working
        ws_a = await self.ws(a)
        pc = next(d["id"] for d in devices if not d["current"])
        self.assertEqual((await self.client.delete("/api/v1/account/devices/" + pc, headers=self.auth(b))).status, 200)
        while not ws_a.closed:   # (the list of devices may come first)
            await ws_a.receive(timeout=2)
        self.assertTrue(ws_a.closed)
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(a))).status, 401)

        # a new password signs the other devices out
        c = (await (await self.client.post("/api/v1/account/login", json={"login": "ala.k", "password": "correct horse"})).json())["token"]
        r = await self.client.post("/api/v1/account/password", json={"password": "nope nope", "new": "battery staple"},
                                   headers=self.auth(b))
        self.assertEqual(r.status, 403)
        r = await self.client.post("/api/v1/account/password", json={"password": "correct horse", "new": "battery staple"},
                                   headers=self.auth(b))
        self.assertEqual((await r.json())["signedOut"], 1)
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(c))).status, 401)
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(b))).status, 200)

        # a forgotten password: the recovery key sets a new one and is replaced
        r = await self.client.post("/api/v1/account/recover", json={"login": "ala.k", "recovery": "AAAA-BBBB-CCCC-DDDD-EEEE",
                                                                   "password": "new password"})
        self.assertEqual((await r.json())["error"], "bad_recovery")
        r = await self.client.post("/api/v1/account/recover", json={"login": "ala.k", "recovery": recovery.lower().replace("-", " "),
                                                                   "password": "new password"})
        self.assertEqual(r.status, 200)
        data = await r.json()
        self.assertNotEqual(data["recovery"], recovery)
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(b))).status, 401)
        d = data["token"]
        r = await self.client.post("/api/v1/account/recover", json={"login": "ala.k", "recovery": recovery, "password": "again again"})
        self.assertEqual(r.status, 401)   # the old key is gone
        r = await self.client.post("/api/v1/account/recovery", json={"password": "new password"}, headers=self.auth(d))
        self.assertNotEqual((await r.json())["recovery"], data["recovery"])

        # signing out
        self.assertEqual((await self.client.post("/api/v1/account/logout", headers=self.auth(d))).status, 200)
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(d))).status, 401)

    async def test_new_account_with_login(self):
        r = await self.client.post("/api/v1/account", json={"login": "ola", "password": "secret pass", "name": "Ola"})
        data = await r.json()
        self.assertEqual(data["user"]["name"], "Ola")
        me = await (await self.client.get("/api/v1/me", headers=self.auth(data["token"]))).json()
        self.assertEqual(me["user"]["login"], "ola")

    async def test_signing_in_brings_the_device_along(self):
        # the account with a login, on one device
        a, owner = await self.register("Ala")
        await self.client.post("/api/v1/account", json={"login": "ala", "password": "correct horse"}, headers=self.auth(a))
        await self.client.post("/api/v1/library/liked", json={"track": YT}, headers=self.auth(a))
        mirror = {"name": "Mix", "origin": "ytmusic:PL1"}
        await self.client.post("/api/v1/playlists", json=mirror, headers=self.auth(a))

        # another device used Nokturn on its own: a shared playlist, likes, the same mirrored playlist
        b, guest = await self.register("Laptop")
        p = await (await self.client.post("/api/v1/playlists", json={"name": "Road trip"}, headers=self.auth(b))).json()
        friend, _ = await self.register("Friend")
        await self.client.post(f"/api/v1/playlists/{p['id']}/join", headers=self.auth(friend))
        await self.client.post(f"/api/v1/playlists/{p['id']}/tracks", json={"tracks": [YT2]}, headers=self.auth(b))
        await self.client.post("/api/v1/library/liked", json={"track": YT2}, headers=self.auth(b))
        await self.client.post("/api/v1/playlists", json=mirror, headers=self.auth(b))
        ws_friend = await self.ws(friend)

        r = await self.client.post("/api/v1/account/login", json={"login": "ala", "password": "correct horse"},
                                   headers=self.auth(b))
        self.assertEqual(r.status, 200)
        b2 = (await r.json())["token"]
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(b))).status, 401)   # gone
        self.assertEqual((await self.next_of(ws_friend, "playlist"))["id"], p["id"])
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual({t["id"] for t in lib["liked"]}, {YT["id"], YT2["id"]})
        mine = (await (await self.client.get("/api/v1/playlists", headers=self.auth(b2))).json())["playlists"]
        self.assertEqual(sorted(x["name"] for x in mine), ["Mix", "Road trip"])   # one copy of the mirror
        road = next(x for x in mine if x["name"] == "Road trip")
        self.assertEqual(road["owner"]["id"], owner["id"])
        full = await (await self.client.get(f"/api/v1/playlists/{p['id']}", headers=self.auth(friend))).json()
        self.assertEqual(full["tracks"][0]["addedBy"], owner["id"])
        self.assertIn(owner["id"], [m["id"] for m in full["members"]])
        self.assertNotIn(guest["id"], [m["id"] for m in full["members"]])
        await ws_friend.close()

        # a device signed in to another account only leaves it
        c, _ = await self.register("Other")
        await self.client.post("/api/v1/account", json={"login": "other", "password": "correct horse"}, headers=self.auth(c))
        r = await self.client.post("/api/v1/account/login", json={"login": "ala", "password": "correct horse"},
                                   headers=self.auth(c))
        self.assertEqual(r.status, 200)
        self.assertEqual((await self.client.get("/api/v1/me", headers=self.auth(c))).status, 401)
        r = await self.client.post("/api/v1/account/login", json={"login": "other", "password": "correct horse"})
        self.assertEqual(r.status, 200)   # that account is still there

    async def test_login_rate_limit(self):
        for _ in range(10):
            await self.client.post("/api/v1/account/login", json={"login": "ala", "password": "wrong one"})
        r = await self.client.post("/api/v1/account/login", json={"login": "ala", "password": "wrong one"})
        self.assertEqual(r.status, 429)

    async def test_limits_per_client_behind_a_proxy(self):
        # every request comes from the proxy (here: localhost); each client has its own count
        for _ in range(30):
            await self.client.post("/api/v1/account/login", json={"login": "x" + str(_), "password": "wrong one"},
                                   headers={"X-Forwarded-For": "203.0.113.7"})
        r = await self.client.post("/api/v1/account/login", json={"login": "other", "password": "wrong one"},
                                   headers={"X-Forwarded-For": "203.0.113.7"})
        self.assertEqual(r.status, 429)
        r = await self.client.post("/api/v1/account/login", json={"login": "other", "password": "wrong one"},
                                   headers={"X-Forwarded-For": "198.51.100.9"})
        self.assertEqual(r.status, 401)

    async def test_register_and_rename(self):
        token, user = await self.register("  Ala\n  Kot ")
        self.assertEqual(user["name"], "Ala Kot")
        r = await self.client.get("/api/v1/me", headers=self.auth(token))
        self.assertEqual((await r.json())["user"]["id"], user["id"])
        r = await self.client.patch("/api/v1/me", json={"name": "Ola"}, headers=self.auth(token))
        self.assertEqual((await r.json())["user"]["name"], "Ola")
        r = await self.client.get("/api/v1/me", headers=self.auth("wrong"))
        self.assertEqual(r.status, 401)

    async def test_bad_json(self):
        r = await self.client.post("/api/v1/register", data="nope", headers={"Content-Type": "application/json"})
        self.assertEqual(r.status, 400)
        self.assertEqual((await r.json())["error"], "bad_request")

    # ---- shares ---------------------------------------------------------

    async def test_share_link(self):
        token, _ = await self.register()
        r = await self.client.post("/api/v1/shares", json={"track": YT}, headers=self.auth(token))
        data = await r.json()
        self.assertTrue(data["url"].startswith("https://nokturn.example/t/"))
        again = await (await self.client.post("/api/v1/shares", json={"track": YT}, headers=self.auth(token))).json()
        self.assertEqual(again["code"], data["code"])

        share = await (await self.client.get(f'/api/v1/shares/{data["code"]}')).json()
        self.assertEqual(share["track"]["title"], "Track one")
        self.assertEqual(share["by"], "Ala")

        page = await self.client.get(f'/t/{data["code"]}', headers={"Accept-Language": "pl-PL,pl;q=0.9"})
        html = await page.text()
        self.assertIn("Otwórz w Nokturn", html)
        self.assertIn(f'nokturn://t/{data["code"]}', html)
        self.assertIn('og:image', html)
        self.assertIn("music.youtube.com/watch?v=dQw4w9WgXcQ", html)

        r = await self.client.post("/api/v1/shares", json={"track": LOCAL}, headers=self.auth(token))
        self.assertEqual(r.status, 400)
        self.assertEqual((await self.client.get("/t/missing")).status, 404)

    async def test_share_escapes_html(self):
        token, _ = await self.register()
        evil = dict(YT, title='<script>alert(1)</script>', cover='javascript:alert(1)')
        data = await (await self.client.post("/api/v1/shares", json={"track": evil}, headers=self.auth(token))).json()
        html = await (await self.client.get(f'/t/{data["code"]}')).text()
        self.assertNotIn("<script>", html)
        self.assertNotIn("javascript:", html)

    # ---- shared playlists -----------------------------------------------

    async def test_shared_playlist_flow(self):
        owner, _ = await self.register("Owner")
        friend, friend_user = await self.register("Friend")
        owner_ws = await self.ws(owner)

        r = await self.client.post("/api/v1/playlists", json={"name": "Road trip", "tracks": [YT, LOCAL]},
                                   headers=self.auth(owner))
        p = await r.json()
        self.assertEqual(p["count"], 1)   # the local file is left out
        self.assertTrue(p["url"].endswith("/p/" + p["id"]))

        preview = await (await self.client.get(f'/api/v1/playlists/{p["id"]}', headers=self.auth(friend))).json()
        self.assertFalse(preview["member"])
        self.assertNotIn("tracks", preview)

        joined = await (await self.client.post(f'/api/v1/playlists/{p["id"]}/join', headers=self.auth(friend))).json()
        self.assertEqual(len(joined["members"]), 2)
        await self.next_of(owner_ws, "playlist")

        added = await (await self.client.post(f'/api/v1/playlists/{p["id"]}/tracks', json={"tracks": [YT, SC]},
                                              headers=self.auth(friend))).json()
        self.assertEqual(added["added"], 1)   # YT was there already
        self.assertEqual([t["track"]["id"] for t in added["tracks"]], ["yt:dQw4w9WgXcQ", "sc:123456"])
        self.assertEqual(added["tracks"][1]["addedByName"], "Friend")
        changed = await self.next_of(owner_ws, "playlist")
        self.assertEqual(changed["id"], p["id"])

        mine = await (await self.client.get("/api/v1/playlists", headers=self.auth(friend))).json()
        self.assertEqual([x["id"] for x in mine["playlists"]], [p["id"]])

        entry = added["tracks"][0]["entryId"]
        moved = await (await self.client.post(f'/api/v1/playlists/{p["id"]}/tracks/{entry}/move', json={"to": 1},
                                              headers=self.auth(friend))).json()
        self.assertEqual(moved["tracks"][1]["entryId"], entry)
        removed = await (await self.client.delete(f'/api/v1/playlists/{p["id"]}/tracks/{entry}',
                                                  headers=self.auth(friend))).json()
        self.assertEqual(removed["count"], 1)

        r = await self.client.patch(f'/api/v1/playlists/{p["id"]}', json={"name": "x"}, headers=self.auth(friend))
        self.assertEqual(r.status, 403)
        r = await self.client.delete(f'/api/v1/playlists/{p["id"]}', headers=self.auth(friend))
        self.assertEqual(r.status, 403)

        page = await (await self.client.get(f'/p/{p["id"]}')).text()
        self.assertIn("Road trip", page)
        self.assertIn(f'nokturn://p/{p["id"]}', page)

        r = await self.client.post(f'/api/v1/playlists/{p["id"]}/leave', headers=self.auth(friend))
        self.assertEqual(r.status, 200)
        r = await self.client.post(f'/api/v1/playlists/{p["id"]}/tracks', json={"tracks": [YT2]}, headers=self.auth(friend))
        self.assertEqual(r.status, 403)

        r = await self.client.delete(f'/api/v1/playlists/{p["id"]}', headers=self.auth(owner))
        self.assertEqual(r.status, 200)
        await self.next_of(owner_ws, "playlist.removed")
        self.assertEqual((await self.client.get(f'/p/{p["id"]}')).status, 404)
        await owner_ws.close()

    # ---- rooms ----------------------------------------------------------

    async def test_room_open_mode(self):
        a, user_a = await self.register("A")
        b, user_b = await self.register("B")
        wa, wb = await self.ws(a), await self.ws(b)

        await wa.send_json({"type": "room.create", "name": "Friday", "mode": "open"})
        room = (await self.next_of(wa, "room"))["room"]
        code = room["code"]
        self.assertEqual(room["hostId"], user_a["id"])

        preview = await (await self.client.get(f"/api/v1/rooms/{code.lower()}")).json()
        self.assertEqual(preview["name"], "Friday")
        html = await (await self.client.get(f"/r/{code}")).text()
        self.assertIn(f"nokturn://r/{code}", html)

        await wb.send_json({"type": "room.join", "code": code})
        room = (await self.next_of(wb, "room"))["room"]
        self.assertEqual(len(room["members"]), 2)
        await self.next_of(wa, "room")

        # Anyone adds; the first track starts on its own.
        await wb.send_json({"type": "room.add", "tracks": [YT, YT2, LOCAL]})
        room = (await self.next_of(wa, "room"))["room"]
        self.assertEqual(len(room["queue"]), 2)
        self.assertEqual(room["current"], 0)
        self.assertTrue(room["playing"])
        self.assertEqual(room["queue"][0]["addedByName"], "B")
        await self.next_of(wb, "room")

        # An early "ended" from someone who isn't the host doesn't skip the track.
        first = room["queue"][0]["itemId"]
        await wb.send_json({"type": "room.ended", "itemId": first})
        await wb.send_json({"type": "ping", "t": 1})
        self.assertEqual((await wb.receive_json(timeout=2))["type"], "pong")

        # The host's "ended" moves the room on.
        await wa.send_json({"type": "room.ended", "itemId": first})
        room = (await self.next_of(wb, "room"))["room"]
        self.assertEqual(room["current"], 1)
        await self.next_of(wa, "room")

        await wb.send_json({"type": "room.pause", "position": 12.5})
        room = (await self.next_of(wa, "room"))["room"]
        self.assertFalse(room["playing"])
        self.assertAlmostEqual(room["position"], 12.5)

        await wa.send_json({"type": "room.leave"})
        await self.next_of(wa, "room.left")
        room = await self.room_where(wb, lambda r: len(r["members"]) == 1)
        self.assertEqual(room["hostId"], user_b["id"])
        await wa.close()
        await wb.close()

    async def test_room_host_mode(self):
        a, _ = await self.register("Host")
        b, user_b = await self.register("Guest")
        wa, wb = await self.ws(a), await self.ws(b)
        await wa.send_json({"type": "room.create", "mode": "host"})
        room = (await self.next_of(wa, "room"))["room"]
        self.assertEqual(room["name"], "Host's room")
        await wb.send_json({"type": "room.join", "code": room["code"]})
        await self.next_of(wb, "room")

        await wb.send_json({"type": "room.add", "tracks": [YT]})
        err = await self.next_of(wb, "error")
        self.assertEqual(err["error"], "host_only")

        await wa.send_json({"type": "room.host", "userId": user_b["id"]})
        room = (await self.next_of(wb, "room"))["room"]
        self.assertEqual(room["hostId"], user_b["id"])
        await wb.send_json({"type": "room.add", "tracks": [YT]})
        room = (await self.next_of(wb, "room"))["room"]
        self.assertEqual(len(room["queue"]), 1)

        await wb.send_json({"type": "room.kick", "userId": room["members"][0]["id"]})
        left = await self.next_of(wa, "room.left")
        self.assertEqual(left["reason"], "kicked")
        await wa.close()
        await wb.close()

    async def test_room_disconnect_grace(self):
        a, user_a = await self.register("A")
        wa = await self.ws(a)
        await wa.send_json({"type": "room.create"})
        code = (await self.next_of(wa, "room"))["room"]["code"]
        await wa.close()
        await asyncio.sleep(0.1)
        room = self.app[app_module.ROOMS].get(code)
        self.assertIn(user_a["id"], room.members)
        self.assertFalse(room.state()["members"][0]["online"])
        wa = await self.ws(a)
        await wa.send_json({"type": "room.join", "code": code})
        room = (await self.next_of(wa, "room"))["room"]
        self.assertTrue(room["members"][0]["online"])
        await wa.close()

    async def test_unknown_room(self):
        a, _ = await self.register()
        wa = await self.ws(a)
        await wa.send_json({"type": "room.join", "code": "ZZZZZZ"})
        self.assertEqual((await self.next_of(wa, "error"))["error"], "no_room")
        self.assertEqual((await self.client.get("/r/ZZZZZZ")).status, 404)
        await wa.close()

    async def test_likes_in_order_and_mirrored_playlists(self):
        a, _ = await self.register("Ala")
        items = [{"track": YT, "at": 1000}, {"track": YT2, "at": 2000}]
        r = await self.client.post("/api/v1/library/liked", json={"items": items}, headers=self.auth(a))
        self.assertEqual(r.status, 200)
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual([t["id"] for t in lib["liked"]], [YT2["id"], YT["id"]])
        # moved: the same like with a newer time comes first
        await self.client.post("/api/v1/library/liked", json={"track": YT, "at": 3000}, headers=self.auth(a))
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual([t["id"] for t in lib["liked"]], [YT["id"], YT2["id"]])

        r = await self.client.post("/api/v1/playlists", json={"name": "Copy", "tracks": [YT], "origin": "ytmusic:PL1"},
                                   headers=self.auth(a))
        p = await r.json()
        self.assertEqual(p["origin"], "ytmusic:PL1")
        r = await self.client.put(f'/api/v1/playlists/{p["id"]}/tracks', json={"tracks": [YT2, YT]}, headers=self.auth(a))
        self.assertEqual([e["track"]["id"] for e in (await r.json())["tracks"]], [YT2["id"], YT["id"]])
        b, _ = await self.register("Ola")
        r = await self.client.put(f'/api/v1/playlists/{p["id"]}/tracks', json={"tracks": []}, headers=self.auth(b))
        self.assertEqual(r.status, 403)

    async def test_playlist_password(self):
        a, _ = await self.register("Ala")
        b, _ = await self.register("Ola")
        p = await (await self.client.post("/api/v1/playlists", json={"name": "Secret", "tracks": [YT]},
                                          headers=self.auth(a))).json()
        r = await self.client.patch(f'/api/v1/playlists/{p["id"]}', json={"password": "kot123"}, headers=self.auth(a))
        self.assertTrue((await r.json())["protected"])
        preview = await (await self.client.get(f'/api/v1/playlists/{p["id"]}', headers=self.auth(b))).json()
        self.assertEqual((preview["name"], preview["protected"]), ("", True))
        r = await self.client.post(f'/api/v1/playlists/{p["id"]}/join', headers=self.auth(b))
        self.assertEqual((await r.json())["error"], "password_required")
        r = await self.client.post(f'/api/v1/playlists/{p["id"]}/join', json={"password": "pies"}, headers=self.auth(b))
        self.assertEqual((await r.json())["error"], "bad_password")
        r = await self.client.post(f'/api/v1/playlists/{p["id"]}/join', json={"password": "kot123"}, headers=self.auth(b))
        self.assertEqual(r.status, 200)
        self.assertEqual(len((await r.json())["tracks"]), 1)
        page = await (await self.client.get(f'/p/{p["id"]}')).text()
        self.assertNotIn("Secret", page)
        await self.client.patch(f'/api/v1/playlists/{p["id"]}', json={"password": ""}, headers=self.auth(a))
        preview = await (await self.client.get(f'/api/v1/playlists/{p["id"]}', headers=self.auth(b))).json()
        self.assertFalse(preview["protected"])

    async def test_organizer(self):
        a, _ = await self.register("Ala")
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertIsNone(lib["organizer"])
        body = {"folders": [{"id": "f1", "name": "Rap"}, {"id": "f1", "name": "dup"}, {"id": "", "name": "x"}],
                "assign": {"yt:PL1": "f1", "sp:2": "nope"}, "hidden": ["shared:abc", "shared:abc"],
                "order": ["sp:2", "yt:PL1", "sp:2"], "updated": 1234}
        r = await self.client.put("/api/v1/library/organizer", json=body, headers=self.auth(a))
        self.assertEqual((await r.json())["version"], 1)
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual(lib["organizer"], {"folders": [{"id": "f1", "name": "Rap"}], "assign": {"yt:PL1": "f1"},
                                            "hidden": ["shared:abc"], "order": ["sp:2", "yt:PL1"], "updated": 1234})

    async def test_library_and_pairing(self):
        a, _ = await self.register("Ala")
        r = await self.client.get("/api/v1/library", headers=self.auth(a))
        self.assertEqual(await r.json(), {"version": 0, "liked": [], "history": [], "organizer": None})
        r = await self.client.post("/api/v1/library/liked", json={"track": YT}, headers=self.auth(a))
        self.assertEqual((await r.json())["version"], 1)
        await self.client.post("/api/v1/library/liked", json={"track": YT}, headers=self.auth(a))   # twice: once
        r = await self.client.post("/api/v1/library/liked", json={"track": LOCAL}, headers=self.auth(a))
        self.assertEqual(r.status, 400)
        for t in (YT, YT2, YT):
            await self.client.post("/api/v1/library/history", json={"track": t}, headers=self.auth(a))
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual([t["id"] for t in lib["liked"]], [YT["id"]])
        self.assertEqual([t["id"] for t in lib["history"]], [YT["id"], YT2["id"]])   # latest first, no repeats

        # a second device signs in to the same account with a code
        code = (await (await self.client.post("/api/v1/me/pair", headers=self.auth(a))).json())["code"]
        r = await self.client.post("/api/v1/pair", json={"code": "WRONG123"})
        self.assertEqual(r.status, 404)
        r = await self.client.post("/api/v1/pair", json={"code": code.lower()})
        self.assertEqual(r.status, 200)
        b = (await r.json())["token"]
        self.assertEqual((await self.client.post("/api/v1/pair", json={"code": code})).status, 404)   # single use
        lib_b = await (await self.client.get("/api/v1/library", headers=self.auth(b))).json()
        self.assertEqual(lib_b["version"], lib["version"])
        await self.client.delete("/api/v1/library/liked/" + YT["id"], headers=self.auth(b))
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual(lib["liked"], [])
        await self.client.delete("/api/v1/library/history", headers=self.auth(a))
        self.assertEqual((await (await self.client.get("/api/v1/library", headers=self.auth(b))).json())["history"], [])
        self.assertEqual((await self.client.delete("/api/v1/me")).status, 401)

    async def test_plays_from_every_device_of_the_account(self):
        a, _ = await self.register("Ala")
        code = (await (await self.client.post("/api/v1/me/pair", headers=self.auth(a))).json())["code"]
        b = (await (await self.client.post("/api/v1/pair", json={"code": code})).json())["token"]
        other, _ = await self.register("Bob")
        local = {"id": "local:0123456789abcdef", "source": "local", "title": "Local", "artist": "Band",
                 "genre": "Rock", "path": "C:/Music/secret.flac", "cover": "file:///C:/cover.jpg"}

        def play(track, at, seconds):
            return {"track": track, "at": at, "seconds": seconds}

        r = await self.client.post("/api/v1/library/plays", headers=self.auth(a), json={"plays": [
            play(YT, 1_000_000, 120.5), play(local, 2_000_000, 200),
            play({"id": "x", "source": "nowhere", "title": "T"}, 3_000_000, 1),   # unknown source: skipped
            play(YT2, -5, 10), play(YT2, "soon", 10)]})                            # no usable time: skipped
        self.assertEqual((await r.json())["stored"], 2)
        r = await self.client.post("/api/v1/library/plays", headers=self.auth(b), json={"plays": [
            play(YT, 1_000_000, 90), play(YT2, 4_000_000, 30), play(YT, 1_000_000, 150)]})
        self.assertEqual(r.status, 200)

        r = await self.client.get("/api/v1/library/plays", headers=self.auth(b))
        data = await r.json()
        self.assertEqual([(p[0], p[1], p[2]) for p in data["plays"]],
                         [(YT["id"], 1_000_000, 150.0), (local["id"], 2_000_000, 200.0), (YT2["id"], 4_000_000, 30.0)])
        self.assertEqual([p[3] for p in data["plays"]], [0, 0, 1])   # the devices told apart, not named
        self.assertEqual(set(data["tracks"]), {YT["id"], local["id"], YT2["id"]})
        self.assertNotIn("path", data["tracks"][local["id"]])        # a file's path stays on the device
        self.assertEqual(data["tracks"][local["id"]]["cover"], "")   # and so does a cover that is a local file
        self.assertEqual(data["tracks"][local["id"]]["genre"], "Rock")

        r = await self.client.get("/api/v1/library/plays?from=1500000&to=3500000", headers=self.auth(a))
        self.assertEqual([p[1] for p in (await r.json())["plays"]], [2_000_000])
        self.assertEqual((await self.client.get("/api/v1/library/plays?from=abc", headers=self.auth(a))).status, 400)
        self.assertEqual((await self.client.get("/api/v1/library/plays")).status, 401)
        r = await self.client.get("/api/v1/library/plays", headers=self.auth(other))   # another account's: nothing
        self.assertEqual(await r.json(), {"tracks": {}, "plays": []})
        # plays don't change the library's version, so the devices aren't made to sync on each one
        lib = await (await self.client.get("/api/v1/library", headers=self.auth(a))).json()
        self.assertEqual(lib["version"], 0)

    async def test_plays_move_to_the_account_a_device_signs_in_to(self):
        owner = (await (await self.client.post("/api/v1/account", json={"login": "ala", "password": "password123"},
                                               headers=self.auth((await self.register("Ala"))[0]))).json())
        owner_token = owner.get("token") or (await (await self.client.post(
            "/api/v1/account/login", json={"login": "ala", "password": "password123"})).json())["token"]
        guest, _ = await self.register("Guest")
        await self.client.post("/api/v1/library/plays", headers=self.auth(guest),
                               json={"plays": [{"track": YT, "at": 5_000_000, "seconds": 60}]})
        await self.client.post("/api/v1/library/plays", headers=self.auth(owner_token),
                               json={"plays": [{"track": YT2, "at": 6_000_000, "seconds": 40}]})
        r = await self.client.post("/api/v1/account/login", json={"login": "ala", "password": "password123"},
                                   headers=self.auth(guest))
        self.assertEqual(r.status, 200)
        token = (await r.json())["token"]
        data = await (await self.client.get("/api/v1/library/plays", headers=self.auth(token))).json()
        self.assertEqual([p[1] for p in data["plays"]], [5_000_000, 6_000_000])

    async def test_play_on_another_device_of_the_account(self):
        a, _ = await self.register("Ala")
        code = (await (await self.client.post("/api/v1/me/pair", headers=self.auth(a))).json())["code"]
        b = (await (await self.client.post("/api/v1/pair", json={"code": code})).json())["token"]
        code = (await (await self.client.post("/api/v1/me/pair", headers=self.auth(a))).json())["code"]
        c = (await (await self.client.post("/api/v1/pair", json={"code": code})).json())["token"]
        other, _ = await self.register("Bob")
        await self.client.get("/api/v1/me", headers={**self.auth(a), "X-Nokturn-Device": "Desk"})
        await self.client.get("/api/v1/me", headers={**self.auth(b), "X-Nokturn-Device": "Laptop"})

        ws_a = await self.client.ws_connect("/api/v1/ws", headers=self.auth(a))
        hello_a = await ws_a.receive_json(timeout=2)
        self.assertTrue(hello_a["device"])
        ws_b = await self.client.ws_connect("/api/v1/ws", headers=self.auth(b))
        hello_b = await ws_b.receive_json(timeout=2)
        self.assertNotEqual(hello_a["device"], hello_b["device"])
        # a device is listed once it says what it plays: the browser version doesn't, and isn't
        ws_web = await self.client.ws_connect("/api/v1/ws", headers=self.auth(c))
        hello_web = await ws_web.receive_json(timeout=2)
        await ws_a.send_json({"type": "device.state", "state": {}})
        await ws_b.send_json({"type": "device.state", "state": {}})
        listed = await self.next_of(ws_a, "devices")
        while len(listed["devices"]) < 2:
            listed = await self.next_of(ws_a, "devices")
        self.assertEqual({d["name"] for d in listed["devices"]}, {"Desk", "Laptop"})
        self.assertNotIn(hello_web["device"], [d["id"] for d in listed["devices"]])
        await ws_a.send_json({"type": "device.command", "target": hello_web["device"], "action": "pause"})
        self.assertEqual((await self.next_of(ws_a, "error"))["error"], "no_device")
        await ws_web.close()

        # what one device plays reaches the other, cleaned
        await ws_b.send_json({"type": "device.state", "state": {"trackId": YT["id"], "title": "Track one", "artist": "A",
                                                              "cover": "file:///C:/x.jpg", "position": 12.5,
                                                              "duration": 200, "playing": True, "volume": 3}})
        while True:
            listed = await self.next_of(ws_a, "devices")
            states = [d["state"] for d in listed["devices"] if d["id"] == hello_b["device"] and d["state"] and d["state"]["title"]]
            if states:
                break
        self.assertEqual(states[0]["title"], "Track one")
        self.assertEqual(states[0]["cover"], "")
        self.assertEqual(states[0]["volume"], 1.0)
        self.assertTrue(states[0]["playing"])

        # a queue goes from A to B: only playable tracks travel, the index stays inside the list
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "transfer",
                              "tracks": [YT, LOCAL, YT2], "index": 7, "position": 30})
        command = await self.next_of(ws_b, "device.command")
        self.assertEqual(command["from"], hello_a["device"])
        self.assertEqual(command["action"], "transfer")
        self.assertEqual([t["id"] for t in command["tracks"]], [YT["id"], YT2["id"]])
        self.assertEqual((command["index"], command["position"], command["playing"]), (0, 30.0, True))

        await ws_b.send_json({"type": "device.command", "target": hello_a["device"], "action": "volume", "volume": 0.4})
        command = await self.next_of(ws_a, "device.command")
        self.assertEqual((command["action"], command["volume"]), ("volume", 0.4))
        await ws_b.send_json({"type": "device.command", "target": hello_a["device"], "action": "eqBand", "index": 3,
                              "value": 500})
        command = await self.next_of(ws_a, "device.command")
        self.assertEqual((command["action"], command["index"], command["value"]), ("eqBand", 3, 100.0))
        await ws_b.send_json({"type": "device.command", "target": hello_a["device"], "action": "shuffle", "value": True})
        self.assertEqual((await self.next_of(ws_a, "device.command"))["value"], 1)

        # the rest of a device's state: shuffle, repeat, mute and its equalizer
        await ws_b.send_json({"type": "device.state", "state": {"title": "Track one", "shuffle": True, "repeat": 7,
                                                              "eq": {"enabled": True, "preset": "Rock", "preamp": -3,
                                                                     "bands": [{"freq": 60, "gain": 99, "type": 9}]}}})
        while True:
            listed = await self.next_of(ws_a, "devices")
            state = next(d["state"] for d in listed["devices"] if d["id"] == hello_b["device"])
            if state and state["shuffle"]:
                break
        self.assertEqual(state["repeat"], 0)
        self.assertEqual(state["eq"], {"enabled": True, "preset": "Rock", "preamp": -3.0,
                                       "bands": [{"freq": 60.0, "gain": 30.0, "type": 2, "enabled": True}]})

        # the queue of a device (cleaned), jumping in it and adding to it from another device
        await ws_b.send_json({"type": "device.state", "state": {"title": "Track one", "queueLeft": 40, "queue": [
            {"trackId": YT2["id"], "title": "Track two", "artist": "A", "cover": "file:///x.jpg", "duration": 180},
            "junk", {"title": "No id", "duration": -5}]}})
        while True:
            listed = await self.next_of(ws_a, "devices")
            state = next(d["state"] for d in listed["devices"] if d["id"] == hello_b["device"])
            if state and state["queue"]:
                break
        self.assertEqual([q["title"] for q in state["queue"]], ["Track two", "No id"])
        self.assertEqual((state["queue"][0]["cover"], state["queue"][1]["duration"], state["queueLeft"]), ("", 0.0, 40))
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "jump", "index": 3})
        command = await self.next_of(ws_b, "device.command")
        self.assertEqual((command["action"], command["index"]), ("jump", 3))
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "queueAdd",
                              "tracks": [YT2, LOCAL], "next": True})
        command = await self.next_of(ws_b, "device.command")
        self.assertEqual([t["id"] for t in command["tracks"]], [YT2["id"]])
        self.assertTrue(command["next"])
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "queueAdd", "tracks": [LOCAL]})
        self.assertEqual((await self.next_of(ws_a, "error"))["error"], "bad_request")

        # a device says why it can't do what was asked; only devices of the account get it
        await ws_b.send_json({"type": "device.notice", "target": hello_a["device"], "text": " No engine ", "icon": "evil"})
        notice = await self.next_of(ws_a, "device.notice")
        self.assertEqual((notice["from"], notice["text"], notice["icon"]), (hello_b["device"], "No engine", "close"))

        # its whole equalizer (cleaned), playing along, a radio
        band = {"type": 0, "freq": 80, "gain": 0, "q": 99, "slope": 4, "enabled": True}
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "eq",
                              "eq": {"enabled": True, "limiter": False, "preamp": 3, "preset": "Custom", "bands": [band]}})
        eq = (await self.next_of(ws_b, "device.command"))["eq"]
        self.assertEqual((eq["limiter"], eq["preamp"], eq["bands"][0]["q"], eq["bands"][0]["slope"]), (False, 3, 18, 4))
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "sync", "value": 1,
                              "tracks": [YT], "position": 12.5, "at": 1700000000000, "playing": True})
        command = await self.next_of(ws_b, "device.command")
        self.assertEqual((command["position"], command["at"], command["playing"], command["value"], len(command["tracks"])),
                         (12.5, 1700000000000, True, 1, 1))
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "sync", "tracks": []})
        self.assertEqual((await self.next_of(ws_b, "device.command"))["tracks"], [])
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "radio"})
        self.assertNotIn("tracks", await self.next_of(ws_b, "device.command"))
        await ws_b.send_json({"type": "device.command", "target": hello_a["device"], "action": "leave"})
        self.assertEqual((await self.next_of(ws_a, "device.command"))["action"], "leave")

        # unknown actions, itself and devices of other accounts are refused
        await ws_a.send_json({"type": "device.command", "target": hello_b["device"], "action": "format"})
        self.assertEqual((await self.next_of(ws_a, "error"))["error"], "bad_request")
        ws_other = await self.client.ws_connect("/api/v1/ws", headers=self.auth(other))
        hello_other = await ws_other.receive_json(timeout=2)
        await ws_a.send_json({"type": "device.command", "target": hello_other["device"], "action": "pause"})
        self.assertEqual((await self.next_of(ws_a, "error"))["error"], "no_device")

        # a device that goes away leaves the list
        await ws_b.close()
        while True:
            listed = await self.next_of(ws_a, "devices")
            if len(listed["devices"]) == 1:
                break
        self.assertEqual(listed["devices"][0]["id"], hello_a["device"])
        await ws_a.close()
        await ws_other.close()

    async def test_ws_ticket(self):
        a, user = await self.register("Ala")
        ticket = (await (await self.client.post("/api/v1/ws/ticket", headers=self.auth(a))).json())["ticket"]
        ws = await self.client.ws_connect("/api/v1/ws?ticket=" + ticket)
        self.assertEqual((await ws.receive_json(timeout=2))["user"]["id"], user["id"])
        await ws.close()
        with self.assertRaises(Exception):   # single use
            await self.client.ws_connect("/api/v1/ws?ticket=" + ticket)


class RoomLogicTest(unittest.TestCase):
    def setUp(self):
        self.room = Room("ABCDEF", "Test", "open", "a")
        self.room.join({"id": "a", "name": "A"})
        self.room.join({"id": "b", "name": "B"})

    def test_queue_and_navigation(self):
        r = self.room
        r.add("a", [YT, YT2])
        self.assertEqual(r.current, 0)
        r.next("b")
        self.assertEqual(r.current, 1)
        r.next("b")
        self.assertTrue(r.finished)
        self.assertFalse(r.playing)
        r.add("b", [SC])           # adding after the end starts the new track
        self.assertEqual(r.current, 2)
        self.assertTrue(r.playing)
        r.previous("a")            # at the start of a track: back to the previous one
        self.assertEqual(r.current, 1)

    def test_play_next_and_remove_current(self):
        r = self.room
        r.add("a", [YT, YT2])
        r.add("a", [SC], play_next=True)
        self.assertEqual([i["track"]["id"] for i in r.queue], ["yt:dQw4w9WgXcQ", "sc:123456", "yt:aaaaaaaaaaa"])
        r.remove("a", r.queue[0]["itemId"])
        self.assertEqual(r.current_item()["track"]["id"], "sc:123456")
        r.remove("a", r.queue[-1]["itemId"])
        r.remove("a", r.queue[0]["itemId"])
        self.assertTrue(r.finished)

    def test_shuffle_and_clear_upcoming(self):
        r = self.room
        tracks = [dict(YT, id=f"yt:track{i:06d}") for i in range(12)]
        r.add("a", tracks)
        r.next("a")
        playing = r.current_item()["itemId"]
        before = [i["itemId"] for i in r.queue]
        r.shuffle("b")
        after = [i["itemId"] for i in r.queue]
        self.assertEqual(after[:2], before[:2])            # the played and the playing track stay put
        self.assertEqual(sorted(after[2:]), sorted(before[2:]))
        self.assertEqual(r.current_item()["itemId"], playing)
        r.clear("b")
        self.assertEqual([i["itemId"] for i in r.queue], before[:2])
        self.assertEqual(r.current_item()["itemId"], playing)
        r.set_mode("a", "host")
        with self.assertRaises(RoomError):
            r.clear("b")

    def test_overdue_track_advances(self):
        r = self.room
        r.add("a", [YT, YT2])
        r.since -= int((YT["duration"] + rooms_module.END_SLACK + 1) * 1000)
        self.assertTrue(r.tick())
        self.assertEqual(r.current, 1)

    def test_host_mode_permissions(self):
        r = self.room
        r.set_mode("a", "host")
        with self.assertRaises(RoomError):
            r.add("b", [YT])
        with self.assertRaises(RoomError):
            r.set_mode("b", "open")
        r.add("a", [YT])
        self.assertFalse(r.ended("b", r.current_item()["itemId"]))

    def test_offline_host_hands_over(self):
        r = self.room
        r.disconnect("a")
        r.members["a"]["left_at"] -= rooms_module.OFFLINE_GRACE / 3 + 1
        self.assertTrue(r.expire_members())
        self.assertEqual(r.host_id, "b")
        r.members["a"]["left_at"] -= rooms_module.OFFLINE_GRACE
        r.expire_members()
        self.assertNotIn("a", r.members)

    def test_empty_room_expires(self):
        r = self.room
        r.leave("a")
        r.leave("b")
        self.assertFalse(r.is_expired())
        self.assertTrue(r.is_expired(now=r.empty_since + rooms_module.EMPTY_ROOM_TTL + 1))


if __name__ == "__main__":
    unittest.main()
