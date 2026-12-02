#!/usr/bin/env python3
"""Generate the Radio icosphere from Natural Earth land and country boundaries (public domain).

Usage: generate_globe_mesh.py ne_110m_land.geojson ne_50m_admin_0_countries.geojson
Pillow is required for offline land classification.
"""
import argparse
from collections import Counter, defaultdict
import json
import math
from pathlib import Path

from PIL import Image, ImageDraw

GOLDEN_RATIO = (1 + math.sqrt(5)) / 2
FACE_COUNT = 7200


def unit(vector):
    length = math.sqrt(sum(v * v for v in vector))
    return tuple(v / length for v in vector)


def spaced_edges(vertices, edges, count):
    """Choose the edge farthest from any already selected edge at each step."""
    directions = [unit(tuple(a + b for a, b in zip(vertices[u], vertices[v])))
                  for u, v in edges]
    nearest = [-math.inf] * len(edges)
    for _ in range(count):
        index = min(range(len(edges)), key=nearest.__getitem__)
        x, y, z = directions[index]
        nearest[index] = math.inf
        for i, (u, v, w) in enumerate(directions):
            nearest[i] = max(nearest[i], x * u + y * v + z * w)
        yield index


def icosphere():
    t = GOLDEN_RATIO
    vertices = list(map(unit, [
        (-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0),
        (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
        (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1),
    ]))
    faces = [
        (0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11),
        (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
        (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9),
        (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1),
    ]
    # Each base face is paired with a neighbour along one shared edge.
    pairs = [
        (0, 1), (2, 3), (4, 7), (5, 15), (6, 16),
        (8, 17), (9, 18), (10, 11), (12, 13), (14, 19),
    ]
    edges = {}

    def midpoint(a, b):
        key = tuple(sorted((a, b)))
        if key not in edges:
            edges[key] = len(vertices)
            vertices.append(unit(tuple(x + y for x, y in zip(vertices[a], vertices[b]))))
        return edges[key]

    for _ in range(4):
        edges.clear()
        refined = []
        for a, b, c in faces:
            ab, bc, ca = midpoint(a, b), midpoint(b, c), midpoint(c, a)
            refined.extend(((a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)))

        # Pair the two corners that touch the shared edge with their counterparts.
        # The remaining corner pairs with the centre of its own parent face.
        child_pairs = []
        for a, b in pairs:
            shared = set(faces[a]) & set(faces[b])
            for vertex in sorted(shared):
                child_pairs.append((4 * a + faces[a].index(vertex), 4 * b + faces[b].index(vertex)))
            for index in (a, b):
                opposite, = set(faces[index]) - shared
                child_pairs.append((4 * index + faces[index].index(opposite), 4 * index + 3))
        faces, pairs = refined, child_pairs

    # Split selected pairs on their shared edge. Each split adds two faces
    # without leaving a midpoint on only one side of an edge.
    edges.clear()
    split = [(face,) for face in faces]
    assert sorted(index for pair in pairs for index in pair) == list(range(len(faces)))
    shared_edges = [tuple(sorted(set(faces[a]) & set(faces[b]))) for a, b in pairs]
    extra_pairs, remainder = divmod(FACE_COUNT - len(faces), 2)
    assert remainder == 0 and 0 <= extra_pairs <= len(pairs)
    for pair_index in spaced_edges(vertices, shared_edges, extra_pairs):
        a, b = pairs[pair_index]
        shared = shared_edges[pair_index]
        mid = midpoint(*shared)
        for index in (a, b):
            triangle = faces[index]
            for i in range(3):
                x, y, z = triangle[i], triangle[(i + 1) % 3], triangle[(i + 2) % 3]
                if x in shared and y in shared:
                    split[index] = ((x, mid, z), (mid, y, z))
                    break

    faces = [face for pair in split for face in pair]
    edge_counts = Counter(tuple(sorted((face[i], face[(i + 1) % 3]))) for face in faces for i in range(3))
    assert len(faces) == FACE_COUNT and len(vertices) == FACE_COUNT // 2 + 2
    assert set(edge_counts.values()) == {2}
    return vertices, faces


MASK_WIDTH, MASK_HEIGHT = 2880, 1440
SAMPLES = [(2, 2, 2), (4, 1, 1), (1, 4, 1), (1, 1, 4),
           (3, 3, 0), (0, 3, 3), (3, 0, 3)]


def polygons(geometry):
    coords = geometry["coordinates"]
    return [coords] if geometry["type"] == "Polygon" else coords


def draw_polygon(draw, polygon, value):
    # Natural Earth splits GeoJSON rings at the antimeridian.
    for i, ring in enumerate(polygon):
        draw.polygon([((lon + 180) * 8, (90 - lat) * 8) for lon, lat in ring],
                     fill=value if i == 0 else 0)


def map_data(land, countries):
    land_mask = Image.new("1", (MASK_WIDTH, MASK_HEIGHT))
    paint_land = ImageDraw.Draw(land_mask)
    for feature in json.loads(land.read_text())["features"]:
        for polygon in polygons(feature["geometry"]):
            draw_polygon(paint_land, polygon, 1)

    country_mask = Image.new("I", (MASK_WIDTH, MASK_HEIGHT))
    paint_country = ImageDraw.Draw(country_mask)
    locations = {}
    for feature in json.loads(countries.read_text())["features"]:
        props = feature["properties"]
        code = props["ISO_A2_EH"]
        if len(code) != 2 or not code.isalpha():
            continue
        if code not in locations:
            lon, lat = map(math.radians, (props["LABEL_X"], props["LABEL_Y"]))
            locations[code] = (len(locations) + 1, (math.cos(lat) * math.sin(lon),
                               math.sin(lat), math.cos(lat) * math.cos(lon)))
        for polygon in polygons(feature["geometry"]):
            draw_polygon(paint_country, polygon, locations[code][0])
    return land_mask, country_mask, locations


def face_samples(points):
    for weights in SAMPLES:
        x, y, z = unit(tuple(sum(weight * xyz[axis] for weight, xyz in zip(weights, points))
                             for axis in range(3)))
        lon = math.degrees(math.atan2(x, z))
        lat = math.degrees(math.asin(y))
        yield int((lon + 180) * 8) % MASK_WIDTH, min(MASK_HEIGHT - 1, max(0, int((90 - lat) * 8)))


def face_normal(points):
    a, b, c = points
    u = tuple(b[i] - a[i] for i in range(3))
    v = tuple(c[i] - a[i] for i in range(3))
    normal = unit(tuple(u[(i + 1) % 3] * v[(i + 2) % 3] - u[(i + 2) % 3] * v[(i + 1) % 3]
                        for i in range(3)))
    assert sum(n * x for n, x in zip(normal, a)) > 0
    return normal


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("land", type=Path)
    parser.add_argument("countries", type=Path)
    args = parser.parse_args()
    land, country_mask, locations = map_data(args.land, args.countries)
    vertices, faces = icosphere()
    output = Path(__file__).resolve().parents[1] / "src/gui/streaming/globe_mesh.h"
    country_faces = defaultdict(list)
    normals = []
    with output.open("w") as stream:
        print("/* Generated by tools/generate_globe_mesh.py from Natural Earth (public domain). */\n", file=stream)
        print("static const int16_t globe_vertices[][3] = {", file=stream)
        for vertex in vertices:
            print("\t{" + ", ".join(str(round(v * 32767)) for v in vertex) + "},", file=stream)
        print("};\n\nstatic const globe_face_t globe_faces[] = {", file=stream)
        for index, indices in enumerate(faces):
            points = [vertices[i] for i in indices]
            normal = face_normal(points)
            normals.append(normal)
            samples = list(face_samples(points))
            land_count = sum(bool(land.getpixel(pixel)) for pixel in samples)
            counts = Counter(country_mask.getpixel(pixel) for pixel in samples)
            counts.pop(0, None)
            if counts:
                country, votes = counts.most_common(1)[0]
                if votes >= 3:
                    country_faces[country].append(index)
            print("\t{{%d, %d, %d}, {%d, %d, %d}, %d}," %
                  (*indices, *(round(v * 127) for v in normal), land_count), file=stream)
        print("};\n\nstatic const uint16_t globe_country_faces[] = {", file=stream)
        ranges = []
        start = 0
        for code, (country, direction) in sorted(locations.items()):
            cells = country_faces[country]
            if not cells:
                # Keep a cell for islands and microstates smaller than the mesh.
                cells = [max(range(len(faces)), key=lambda i: sum(a * b for a, b in zip(normals[i], direction)))]
            for i in range(0, len(cells), 16):
                print("\t" + ", ".join(map(str, cells[i:i + 16])) + ",", file=stream)
            ranges.append((code, start, len(cells)))
            start += len(cells)
        print("};\n\nstatic const globe_country_t globe_countries[] = {", file=stream)
        for code, offset, count in ranges:
            print(f'\t{{"{code}", {offset}, {count}}},', file=stream)
        print("};", file=stream)

if __name__ == "__main__":
    main()
