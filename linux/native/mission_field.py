# SPDX-License-Identifier: GPL-3.0-or-later
"""Use a local battlefield for scripted single-player missions.

A mission names its terrain file, but carries its own object, house and trigger
sections. Only the game map reader and the terrain converter interpret that
file. In particular the multiplayer map cannot replace the mission's script.
"""
from subprocess import TimeoutExpired

from base_map import distance, field_ore, install_ore, rectangle
from battlefield_reference import split_reference, valid_map_name
from skirmish_map import add_contours, read_field, terrain, write_ground
from trial_civilians import import_sites, populate
from trial_overlays import high_bridges, overlay_data
from mission_movies import MissionMovies
from mission_technology import SITES, Technology
from trial_scenario import TERRAIN, parse, require, validate

SIZES = {"Hub": (2, 2), "Post": (2, 2), "Works": (5, 3), "Plant": (3, 3),
         "Power": (2, 2), "Pad": (2, 2), "Watch": (2, 2), **dict.fromkeys(SITES, (2, 2))}


def foundation(kind, x, y):
    return rectangle(x, y, *SIZES[kind])


def local_file(directory, name):
    # The scenario reader caps an entire INI line at 512 characters.
    require(len("File=" + name) <= 512 and name.strip() == name and valid_map_name(name), "Battlefield/File")
    path, _ = split_reference(name)
    require(not (directory / path).is_symlink(), "Battlefield/File")
    return str(directory / name)


class Field:
    def __init__(self, root, command, reference, campaign=None):
        try:
            dims, points, tiles, packed, extra, minerals, spans, objects = read_field(
                root, command, reference, mission=True, chapter=campaign.chapter if campaign else 0)
        except TimeoutExpired as exc:
            raise ValueError("timed out reading mission battlefield") from exc
        self.dims, self.points = dims, points
        self.terrain = terrain(packed)
        self.tiles, scenery = populate(root, dims, tiles, [p[:2] for p in points], minerals, spans, objects)
        self.scenery = parse(scenery)
        self.candidates = [item for item in objects[0] if item[0] >= 3]
        self.cells = {(x, y) for x, y, _, flags in self.tiles if flags & 1}
        self.ground = {(x, y) for x, y, _, flags in self.tiles if flags & 5 == 5}
        sea_tiles = {i + 30 for i, (material, slope) in enumerate(extra) if material == 9 and not slope}
        self.water = {(x, y): z for x, y, z, flags in self.tiles
                      if flags & 1 and flags >> 3 in sea_tiles and (x, y) not in spans}
        self.minerals = {p: n for p, n in minerals.items() if p in self.ground}
        self.spans = spans
        blocked, _ = high_bridges(self.tiles, spans)
        self.flat = {(x, y): z for x, y, z, flags in self.tiles if flags & 7 == 7 and
                     x + y > dims[0] + 2*dims[4] + z and (x, y) not in blocked and
                     (x, y) not in self.minerals}
        if campaign:
            campaign.add(self.tiles, extra, spans)
            self.terrain += overlay_data(spans, self.minerals)
        else:
            write_ground(root, self.tiles, extra, spans)
            self.terrain += field_ore(root, self.minerals, spans)
        print(f"ra2: mission field {dims[0]}x{dims[1]}, {len(self.cells)} local cells, "
              f"{len(self.minerals)} deposits", flush=True)

    def point(self, x, y, label):
        require((x, y) in self.cells, f"{label} outside playable area at {x},{y}")

    def placement(self, kind, x, y, label):
        if kind in SIZES:
            if kind in SITES:
                for i, j in foundation(kind, x, y):
                    self.point(i, j, label)
                    require((i, j) not in self.minerals, f"{label} on ore at {i},{j}")
                    require((i, j) not in self.water and (i, j) not in self.spans,
                            f"{label} needs land without bridges at {i},{j}")
            z = self.flat.get((x, y))
            require(z is not None and all(self.flat.get(p) == z for p in foundation(kind, x, y)),
                    f"{label} needs level ground at {x},{y}")
        else:
            require((x, y) in self.ground, f"{label} needs passable ground at {x},{y}")

    def attach(self, ini, *, tech_sites=False):
        # Chapters can share a battlefield but have different units and
        # buildings. Recalculate placements after validating each script.
        sites = []
        if tech_sites:
            reserved = {p[:2] for p in self.points}
            reserved.update(self.spans)
            for section in ("Structures", "Units", "Aircraft", "Infantry"):
                if section not in ini:
                    continue
                for row in ini[section].values():
                    parts = row.split(",")
                    x, y = map(int, parts[3:5])
                    w, h = SIZES.get(parts[1], (3, 3) if parts[1] == "Dock" else (1, 1))
                    reserved.update(rectangle(x, y, w, h))
            sites, _ = import_sites(self.candidates, self.flat, reserved)
        w, h, base, x, y, dx, dy = self.dims
        ini["Map"] = dict(Size=f"0,0,{w},{h}", LocalSize=f"{x},{y},{dx},{dy}",
                          Level=str(base), Theater="TEMPERATE")
        require(ini.has_option("Waypoints", "0"), "missing camera Waypoints/0")
        ini["Basic"].update(HomeCell="0", AltHomeCell="0")
        for section in self.scenery.sections():
            if section != "Structures" or section not in ini:
                ini[section] = self.scenery[section]
            else:
                for i, row in enumerate(self.scenery[section].values(), 1000):
                    ini[section][str(i)] = row
        if sites:
            if "Structures" not in ini:
                ini.add_section("Structures")
            first = 1000 + len(self.scenery["Structures"]) if "Structures" in self.scenery else 1000
            for i, row in enumerate(sites, first):
                ini["Structures"][str(i)] = row

    def starting_positions(self, start):
        if self.points:
            require(1 <= start <= len(self.points) and self.points[start - 1][2],
                    "choose a starting point inside the playable area")
            target = self.points[start - 1][:2]
        else:
            require(start == 1 and self.ground, "map has no starting points")
            target = tuple(sum(axis) // len(self.ground) for axis in zip(*self.ground))
        # Keep the initial encounter near the camera. Try each orientation
        # before moving the whole formation away from the requested start.
        for x, y in sorted(self.flat, key=lambda p: (distance(p, target), p)):
            z = self.flat[x, y]
            if not all(self.flat.get(p) == z for p in rectangle(x, y, 2, 2)):
                continue
            for a, b in ((1, 1), (-1, -1), (1, -1), (-1, 1)):
                scout = x + 3*a, y + 2*b
                other = scout[0] + 3*a, scout[1] + b
                if all(self.flat.get((scout[0] + i*a, scout[1] + j*b)) == z
                       for i in range(4) for j in range(2)):
                    return (x, y), scout, other
        raise ValueError("no level area for the base and both scouts")


class Fields:
    """The engine loads the theater sprites once for a campaign."""
    def __init__(self, root, command, *, mixed=False, replay=False):
        self.root, self.command = root, command
        self.mixed = mixed
        self.chapter = 0
        self.contours = {}
        self.materials = None
        self.bridge_types = {}
        self.movies = MissionMovies(root, replay=replay)
        self.technology = Technology(root)
        self.field = self.reference = None
        self.terrain = b""

    def add(self, tiles, extra, spans):
        if self.materials is not None and self.materials != extra:
            raise ValueError("inconsistent terrain numbering across chapters")
        self.materials = extra
        add_contours(self.contours, tiles)
        # Only the set of bridge types affects the shared rules. Each
        # chapter's overlay contains its actual deck positions and damage.
        for span in spans.values():
            self.bridge_types[span[0]] = span

    def finish(self):
        self.movies.finish()
        if self.materials is not None:
            write_ground(self.root, (), self.materials, self.bridge_types, contours=self.contours)
            install_ore(self.root, self.bridge_types)

    def select(self, ini, source):
        self.chapter += 1
        self.technology.configure(ini, shared=self.mixed)
        reference = ""
        self.tech_sites = False
        if "Battlefield" in ini:
            settings = ini["Battlefield"]
            require(source and "File" in settings and set(settings) <= {"File", "ImportSites"}, "Battlefield")
            option = settings.get("ImportSites", "no").lower()
            require(option in ("yes", "no"), "Battlefield/ImportSites")
            self.tech_sites = option == "yes"
            require(not self.tech_sites or "Sites" in self.technology.enabled,
                    "Battlefield/ImportSites=yes requires Technology/Sites=yes")
            reference = local_file(source.parent, ini["Battlefield"]["File"])
            ini.remove_section("Battlefield")
        if self.mixed or self.reference != reference:
            self.reference = reference
            self.field = None
            if reference:
                self.field = Field(self.root, self.command, reference, self if self.mixed else None)
            self.terrain = self.field.terrain if self.field else b""
        return self.field


def draft(root, command, example, output, reference, start):
    path, name = split_reference(reference)
    require(path.parent.resolve() == output.parent.resolve(),
            "save the mission in the same directory as its battlefield")
    field = Field(root, command, local_file(output.parent, name))
    ini = parse(example)
    for section in (*TERRAIN, "Header"):
        ini.remove_section(section)
    hub, scout, other = field.starting_positions(start)
    for section, key, (x, y) in (("Structures", "0", hub), ("Units", "0", scout), ("Units", "1", other)):
        row = ini[section][key].split(",")
        row[3:5] = str(x), str(y)
        ini[section][key] = ",".join(row)
    ini["Waypoints"] = {str(i): str(1000*y+x) for i, (x, y) in enumerate((scout, other))}
    validate(ini, parse(example), field)
    ini["Battlefield"] = {"File": name}
    print(f"ra2: base at {hub}, scouts at {scout} and {other}", flush=True)
    return "".join(f"[{s}]\r\n" + "".join(f"{k}={v}\r\n" for k, v in ini[s].items())
                   for s in ini.sections() if ini[s]).encode("utf-8")
