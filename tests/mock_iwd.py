#!/usr/bin/env python3
"""Mock iwd for testing the applet without Wi-Fi hardware.

Implements the parts of iwd's D-Bus API (doc/*-api.txt, iwd 3.x) the applet
uses: ObjectManager, Adapter, Device, Station, Network, KnownNetwork and
AgentManager, including passphrase requests to the registered agent.
Run as root on a system bus that has iwd's dbus policy installed.

Passphrase for every unknown PSK network: "correct horse".
802.1X: like iwd, Connect fails with NotConfigured until a provisioning file
exists in /var/lib/iwd; the directory is polled (iwd uses inotify) and a new
file creates the KnownNetwork. Missing user/password in the file are asked
from the agent. Valid credentials: alice@example.ac.uk / wonderland.
Extra test-only interface test.iwd.Mock: Restart() drops and re-takes the bus
name; GetProfile(name) returns a provisioning file's content.
"""
import os, sys, time
from gi.repository import Gio, GLib

BUS_NAME = "net.connman.iwd"
PASS = "correct horse"
EAP_USER, EAP_PASS = "alice@example.ac.uk", "wonderland"
STORAGE = "/var/lib/iwd"
ADAPTER = "/net/connman/iwd/0"
DEVICE = "/net/connman/iwd/0/4"

XML = """
<node>
 <interface name="org.freedesktop.DBus.ObjectManager">
  <method name="GetManagedObjects"><arg type="a{oa{sa{sv}}}" direction="out"/></method>
  <signal name="InterfacesAdded"><arg type="o"/><arg type="a{sa{sv}}"/></signal>
  <signal name="InterfacesRemoved"><arg type="o"/><arg type="as"/></signal>
 </interface>
 <interface name="net.connman.iwd.AgentManager">
  <method name="RegisterAgent"><arg type="o" direction="in"/></method>
  <method name="UnregisterAgent"><arg type="o" direction="in"/></method>
 </interface>
 <interface name="test.iwd.Mock"><method name="Restart"/>
  <method name="GetProfile"><arg type="s" direction="in"/><arg type="s" direction="out"/></method></interface>
 <interface name="net.connman.iwd.Adapter">
  <property name="Powered" type="b" access="readwrite"/>
  <property name="Name" type="s" access="read"/>
  <property name="Model" type="s" access="read"/>
  <property name="Vendor" type="s" access="read"/>
  <property name="SupportedModes" type="as" access="read"/>
 </interface>
 <interface name="net.connman.iwd.Device">
  <property name="Name" type="s" access="read"/>
  <property name="Address" type="s" access="read"/>
  <property name="Powered" type="b" access="readwrite"/>
  <property name="Adapter" type="o" access="read"/>
  <property name="Mode" type="s" access="readwrite"/>
 </interface>
 <interface name="net.connman.iwd.Station">
  <method name="Scan"/>
  <method name="Disconnect"/>
  <method name="GetOrderedNetworks"><arg type="a(on)" direction="out"/></method>
  <method name="GetHiddenAccessPoints"><arg type="a(sns)" direction="out"/></method>
  <method name="ConnectHiddenNetwork"><arg type="s" direction="in"/></method>
  <property name="State" type="s" access="read"/>
  <property name="Scanning" type="b" access="read"/>
  <property name="ConnectedNetwork" type="o" access="read"/>
 </interface>
 <interface name="net.connman.iwd.Network">
  <method name="Connect"/>
  <property name="Name" type="s" access="read"/>
  <property name="Connected" type="b" access="read"/>
  <property name="Device" type="o" access="read"/>
  <property name="Type" type="s" access="read"/>
  <property name="KnownNetwork" type="o" access="read"/>
  <property name="ExtendedServiceSet" type="ao" access="read"/>
 </interface>
 <interface name="net.connman.iwd.KnownNetwork">
  <method name="Forget"/>
  <property name="Name" type="s" access="read"/>
  <property name="Type" type="s" access="read"/>
  <property name="Hidden" type="b" access="read"/>
  <property name="AutoConnect" type="b" access="readwrite"/>
  <property name="LastConnectedTime" type="s" access="read"/>
 </interface>
</node>"""
NODE = Gio.DBusNodeInfo.new_for_xml(XML)
IFACES = {i.name: i for i in NODE.interfaces}
SIG = {i.name: {p.name: p.signature for p in i.properties} for i in NODE.interfaces}


def log(*a):
    print(time.strftime("%H:%M:%S"), *a, flush=True)


class Mock:
    def __init__(self, conn):
        self.conn = conn
        self.objects = {}  # path -> iface -> {prop: python value}
        self.regs = {}  # path -> [registration ids]
        self.agents = []  # (sender, path)
        self.scan_count = 0
        self.connect_pending = None
        self.register("/", ["org.freedesktop.DBus.ObjectManager", "test.iwd.Mock"], announce=False)
        self.register("/net/connman/iwd", ["net.connman.iwd.AgentManager"], announce=False)
        self.add(ADAPTER, {"net.connman.iwd.Adapter": {
            "Powered": True, "Name": "phy0", "Model": "Wi-Fi 7(802.11be) AX1775*/AX1790*/BE20*/BE401/BE1750* 2x2 (mock)",
            "Vendor": "Intel Corporation", "SupportedModes": ["station", "ap"]}})
        self.add(DEVICE, {"net.connman.iwd.Device": {
            "Name": "wlan0", "Address": "02:00:00:00:00:01", "Powered": True, "Adapter": ADAPTER, "Mode": "station"}})
        self.station_up()
        self.add_known("HomeNet", "psk", last="2026-12-12T21:14:03Z")
        self.nets = {}  # path -> signal
        for name, typ, sig in [("HomeNet", "psk", -4500), ("Cafe Free", "open", -6200),
                               ("Neighbour 5G", "psk", -6900), ("Eduroam", "8021x", -7400),
                               ("Faraway", "psk", -8800)]:
            self.add_network(name, typ, sig)
        GLib.timeout_add(300, self.watch_storage)

    # --- 802.1X provisioning files ---------------------------------------------
    @staticmethod
    def file_name(ssid, typ):
        safe = all(c.isascii() and (c.isalnum() or c in "-_ ") for c in ssid)
        return (ssid if safe else "=" + ssid.encode().hex()) + "." + typ

    def profiles(self):
        try:
            return [f for f in os.listdir(STORAGE) if f.endswith(".8021x")]
        except FileNotFoundError:
            return []

    def watch_storage(self):
        # iwd's invariant: a provisioning file present <=> the network is known.
        # (Comparing snapshots would miss a delete + re-create between polls.)
        now = set(self.profiles())
        for f in now:
            for p, ifs in list(self.objects.items()):
                n = ifs.get("net.connman.iwd.Network")
                if n and n["Type"] == "8021x" and self.file_name(n["Name"], "8021x") == f and n["KnownNetwork"] is None:
                    log("storage: new profile", f)
                    k = self.add_known(n["Name"], "8021x")
                    self.setp(p, "net.connman.iwd.Network", KnownNetwork=k)
        return True

    def read_profile(self, ssid):
        path = os.path.join(STORAGE, self.file_name(ssid, "8021x"))
        settings = {}
        try:
            for line in open(path, encoding="utf-8"):
                if line.startswith("[@pem@"):
                    break
                if "=" in line and not line.startswith("#"):
                    k, v = line.rstrip("\n").split("=", 1)
                    settings[k] = v
        except FileNotFoundError:
            return None
        return settings

    # --- object bookkeeping -------------------------------------------------
    def register(self, path, ifaces, announce=True):
        for iface in ifaces:
            rid = self.conn.register_object(path, IFACES[iface], self.on_call, self.on_get, self.on_set)
            self.regs.setdefault(path, []).append((iface, rid))

    def add(self, path, ifaces):
        new = [i for i in ifaces if i not in self.objects.get(path, {})]
        self.objects.setdefault(path, {}).update({i: dict(p) for i, p in ifaces.items()})
        self.register(path, new)
        self.emit("/", "org.freedesktop.DBus.ObjectManager", "InterfacesAdded",
                  GLib.Variant("(oa{sa{sv}})", (path, {i: self.vprops(path, i) for i in new})))

    def remove(self, path, ifaces=None):
        obj = self.objects.get(path)
        if not obj:
            return
        ifaces = ifaces or list(obj)
        for iface in ifaces:
            obj.pop(iface, None)
            for (ri, rid) in [r for r in self.regs.get(path, []) if r[0] == iface]:
                self.conn.unregister_object(rid)
                self.regs[path].remove((ri, rid))
        if not obj:
            del self.objects[path]
        self.emit("/", "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", GLib.Variant("(oas)", (path, ifaces)))

    def vprops(self, path, iface):
        return {k: GLib.Variant(SIG[iface][k], v) for k, v in self.objects[path][iface].items() if v is not None}

    def setp(self, path, iface, **props):
        changed, gone = {}, []
        for k, v in props.items():
            self.objects[path][iface][k] = v
            if v is None:
                gone.append(k)
            else:
                changed[k] = GLib.Variant(SIG[iface][k], v)
        self.emit(path, "org.freedesktop.DBus.Properties", "PropertiesChanged",
                  GLib.Variant("(sa{sv}as)", (iface, changed, gone)))

    def emit(self, path, iface, name, args):
        self.conn.emit_signal(None, path, iface, name, args)

    @staticmethod
    def hexname(name):
        return name.encode().hex()

    def station_up(self):
        self.add(DEVICE, {"net.connman.iwd.Station": {"State": "disconnected", "Scanning": False, "ConnectedNetwork": None}})

    def add_network(self, name, typ, signal):
        path = f"{DEVICE}/{self.hexname(name)}_{typ}"
        known = f"/net/connman/iwd/{self.hexname(name)}_{typ}"
        self.add(path, {"net.connman.iwd.Network": {
            "Name": name, "Connected": False, "Device": DEVICE, "Type": typ,
            "KnownNetwork": known if known in self.objects else None, "ExtendedServiceSet": []}})
        self.nets[path] = signal
        return path

    def add_known(self, name, typ, last=None, hidden=False):
        path = f"/net/connman/iwd/{self.hexname(name)}_{typ}"
        self.add(path, {"net.connman.iwd.KnownNetwork": {
            "Name": name, "Type": typ, "Hidden": hidden, "AutoConnect": True, "LastConnectedTime": last}})
        return path

    def station(self):
        return self.objects.get(DEVICE, {}).get("net.connman.iwd.Station")

    # --- D-Bus callbacks ------------------------------------------------------
    def on_get(self, conn, sender, path, iface, prop):
        v = self.objects.get(path, {}).get(iface, {}).get(prop)
        return None if v is None else GLib.Variant(SIG[iface][prop], v)

    def on_set(self, conn, sender, path, iface, prop, value):
        v = value.unpack()
        log("Set", path, iface, prop, v)
        if prop == "Powered" and iface == "net.connman.iwd.Device":
            self.setp(path, iface, Powered=v)
            if v:
                self.station_up()
                for name, typ, sig in [("HomeNet", "psk", -4500), ("Cafe Free", "open", -6200)]:
                    self.add_network(name, typ, sig)
            else:
                for p in list(self.nets):
                    self.remove(p)
                self.nets.clear()
                self.remove(DEVICE, ["net.connman.iwd.Station"])
        else:
            self.setp(path, iface, **{prop: v})
        return True

    def on_call(self, conn, sender, path, iface, method, params, inv):
        log("Call", sender, path, iface, method, params.unpack())
        h = getattr(self, f"m_{method}", None)
        if h is None:
            inv.return_dbus_error("org.freedesktop.DBus.Error.UnknownMethod", method)
            return
        h(sender, path, params.unpack(), inv)

    # ObjectManager
    def m_GetManagedObjects(self, sender, path, args, inv):
        out = {p: {i: self.vprops(p, i) for i in ifs} for p, ifs in self.objects.items()}
        inv.return_value(GLib.Variant("(a{oa{sa{sv}}})", (out,)))

    # AgentManager
    def m_RegisterAgent(self, sender, path, args, inv):
        if any(s == sender for s, _ in self.agents):
            inv.return_dbus_error("net.connman.iwd.AlreadyExists", "Agent already registered")
            return
        self.agents.append((sender, args[0]))
        inv.return_value(None)

    def m_UnregisterAgent(self, sender, path, args, inv):
        self.agents = [a for a in self.agents if a != (sender, args[0])]
        inv.return_value(None)

    def m_GetProfile(self, sender, path, args, inv):
        try:
            data = open(os.path.join(STORAGE, args[0]), encoding="utf-8").read()
        except OSError as e:
            inv.return_dbus_error("net.connman.iwd.NotFound", str(e))
            return
        inv.return_value(GLib.Variant("(s)", (data,)))

    def m_Restart(self, sender, path, args, inv):
        inv.return_value(None)
        GLib.timeout_add(100, restart_name)

    # Station
    def m_Scan(self, sender, path, args, inv):
        st = self.station()
        if st["Scanning"]:
            inv.return_dbus_error("net.connman.iwd.Busy", "Operation already in progress")
            return
        inv.return_value(None)
        self.setp(DEVICE, "net.connman.iwd.Station", Scanning=True)

        def done():
            self.scan_count += 1
            if self.scan_count == 1:
                self.add_network("Upstairs", "psk", -6000)
            self.setp(DEVICE, "net.connman.iwd.Station", Scanning=False)
            return False
        GLib.timeout_add(800, done)

    def m_GetOrderedNetworks(self, sender, path, args, inv):
        conn_net = self.station()["ConnectedNetwork"]
        def key(p):
            net = self.objects[p]["net.connman.iwd.Network"]
            return (p != conn_net, net["KnownNetwork"] is None, -self.nets[p])
        inv.return_value(GLib.Variant("(a(on))", ([(p, self.nets[p]) for p in sorted(self.nets, key=key)],)))

    def m_GetHiddenAccessPoints(self, sender, path, args, inv):
        inv.return_value(GLib.Variant("(a(sns))", ([("02:00:00:00:aa:01", -5500, "psk")],)))

    def m_Disconnect(self, sender, path, args, inv):
        self.disconnect()
        inv.return_value(None)

    def disconnect(self):
        st = self.station()
        cur = st["ConnectedNetwork"]
        if cur and cur in self.objects:
            self.setp(cur, "net.connman.iwd.Network", Connected=False)
        self.setp(DEVICE, "net.connman.iwd.Station", State="disconnected", ConnectedNetwork=None)

    def m_ConnectHiddenNetwork(self, sender, path, args, inv):
        ssid = args[0]
        if ssid != "Secret":
            inv.return_dbus_error("net.connman.iwd.NotFound", "Hidden network not found")
            return
        p = self.add_network("Secret", "psk", -5500)
        self.connect(sender, p, inv, hidden=True)

    # Network
    def m_Connect(self, sender, path, args, inv):
        self.connect(sender, path, inv)

    def connect(self, sender, path, inv, hidden=False):
        net = self.objects[path]["net.connman.iwd.Network"]
        profile = None
        if net["Type"] == "8021x":
            profile = self.read_profile(net["Name"])
            if profile is None:
                inv.return_dbus_error("net.connman.iwd.NotConfigured", "Not configured")
                return
        if self.station()["State"] == "connected":
            self.disconnect()
        self.setp(path, "net.connman.iwd.Network", Connected=True)
        self.setp(DEVICE, "net.connman.iwd.Station", State="connecting", ConnectedNetwork=path)

        def finish(ok, err=None):
            if not ok:
                self.setp(path, "net.connman.iwd.Network", Connected=False)
                self.setp(DEVICE, "net.connman.iwd.Station", State="disconnected", ConnectedNetwork=None)
                inv.return_dbus_error(*err)
                return
            if net["KnownNetwork"] is None:
                k = self.add_known(net["Name"], net["Type"], hidden=hidden)
                self.setp(path, "net.connman.iwd.Network", KnownNetwork=k)
            known = self.objects[net["KnownNetwork"]]["net.connman.iwd.KnownNetwork"]
            self.setp(net["KnownNetwork"], "net.connman.iwd.KnownNetwork",
                      LastConnectedTime=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()))
            self.setp(DEVICE, "net.connman.iwd.Station", State="connected")
            inv.return_value(None)

        if profile is not None:
            self.connect_8021x(sender, path, net, profile, finish)
            return
        if net["Type"] == "psk" and net["KnownNetwork"] is None:
            agent = next((a for a in self.agents if a[0] == sender), self.agents[0] if self.agents else None)
            if not agent:
                finish(False, ("net.connman.iwd.NoAgent", "No Agent registered"))
                return

            def on_reply(c, res):
                try:
                    pw = c.call_finish(res).unpack()[0]
                except GLib.Error as e:
                    log("agent error", e.message)
                    finish(False, ("net.connman.iwd.Aborted", "Operation aborted"))
                    return
                log("agent passphrase ok" if pw == PASS else "agent passphrase WRONG")
                if pw == PASS:
                    GLib.timeout_add(600, lambda: finish(True) and False)
                else:
                    GLib.timeout_add(600, lambda: finish(False, ("net.connman.iwd.Failed", "Operation failed")) and False)
            self.conn.call(agent[0], agent[1], "net.connman.iwd.Agent", "RequestPassphrase",
                           GLib.Variant("(o)", (path,)), GLib.VariantType("(s)"), Gio.DBusCallFlags.NONE,
                           60000, None, on_reply)
        else:
            GLib.timeout_add(600, lambda: finish(True) and False)

    def connect_8021x(self, sender, path, net, profile, finish):
        m = profile.get("EAP-Method")
        user = profile.get(f"EAP-{m}-Phase2-Identity")
        pw = profile.get(f"EAP-{m}-Phase2-Password")
        if m not in ("PEAP", "TTLS") or f"EAP-{m}-Phase2-Method" not in profile:
            finish(False, ("net.connman.iwd.Failed", "Operation failed"))
            return
        agent = next((a for a in self.agents if a[0] == sender), self.agents[0] if self.agents else None)

        def check(u, p):
            ok = (u == EAP_USER and p == EAP_PASS)
            log("8021x auth", "ok" if ok else "FAILED", u)
            GLib.timeout_add(600, lambda: (finish(True) if ok else finish(False, ("net.connman.iwd.Failed", "Operation failed"))) and False)

        def on_reply(c, res, have_user):
            try:
                out = c.call_finish(res).unpack()
            except GLib.Error as e:
                log("agent error", e.message)
                finish(False, ("net.connman.iwd.Aborted", "Operation aborted"))
                return
            check(have_user, out[0]) if have_user else check(out[0], out[1])

        if user and pw:
            check(user, pw)
        elif not agent:
            finish(False, ("net.connman.iwd.NoAgent", "No Agent registered"))
        elif not user:
            self.conn.call(agent[0], agent[1], "net.connman.iwd.Agent", "RequestUserNameAndPassword",
                           GLib.Variant("(o)", (path,)), GLib.VariantType("(ss)"), Gio.DBusCallFlags.NONE,
                           60000, None, lambda c, r: on_reply(c, r, None))
        else:
            self.conn.call(agent[0], agent[1], "net.connman.iwd.Agent", "RequestUserPassword",
                           GLib.Variant("(os)", (path, user)), GLib.VariantType("(s)"), Gio.DBusCallFlags.NONE,
                           60000, None, lambda c, r: on_reply(c, r, user))

    # KnownNetwork
    def m_Forget(self, sender, path, args, inv):
        known = self.objects.get(path, {}).get("net.connman.iwd.KnownNetwork", {})
        if known.get("Type") == "8021x":  # iwd removes the provisioning file
            try:
                os.unlink(os.path.join(STORAGE, self.file_name(known["Name"], "8021x")))
            except FileNotFoundError:
                pass
        for p, ifs in list(self.objects.items()):
            n = ifs.get("net.connman.iwd.Network")
            if n and n["KnownNetwork"] == path:
                if n["Connected"]:
                    self.disconnect()
                self.setp(p, "net.connman.iwd.Network", KnownNetwork=None)
        self.remove(path)
        inv.return_value(None)


mock = None
owner_id = None


def on_bus(conn, name):
    global mock
    if mock is None:
        mock = Mock(conn)
    log("bus acquired")


def restart_name():
    global owner_id
    log("restart: releasing name")
    Gio.bus_unown_name(owner_id)
    def again():
        global owner_id
        owner_id = Gio.bus_own_name_on_connection(mock.conn, BUS_NAME, Gio.BusNameOwnerFlags.NONE, None, None)
        log("restart: name re-acquired")
        return False
    GLib.timeout_add(1000, again)
    return False


if __name__ == "__main__":
    conn = Gio.bus_get_sync(Gio.BusType.SYSTEM)
    on_bus(conn, BUS_NAME)
    owner_id = Gio.bus_own_name_on_connection(conn, BUS_NAME, Gio.BusNameOwnerFlags.NONE,
                                              lambda *a: log("name acquired"), lambda *a: log("name lost"))
    GLib.MainLoop().run()
