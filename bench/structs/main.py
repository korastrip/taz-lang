class Vec2:
    __slots__ = ("x", "y")

    def __init__(self, x, y):
        self.x = x
        self.y = y

    def add(self, o):
        return Vec2(self.x + o.x, self.y + o.y)

    def dot(self, o):
        return self.x * o.x + self.y * o.y


class Particle:
    __slots__ = ("pos", "vel")

    def __init__(self, pos, vel):
        self.pos = pos
        self.vel = vel

    def step(self, w, h):
        p = self.pos.add(self.vel)
        v = Vec2(self.vel.x, self.vel.y)  # value copy, as in the other versions
        if p.x < 0:
            p.x = -p.x
            v.x = -v.x
        if p.x >= w:
            p.x = 2 * (w - 1) - p.x
            v.x = -v.x
        if p.y < 0:
            p.y = -p.y
            v.y = -v.y
        if p.y >= h:
            p.y = 2 * (h - 1) - p.y
            v.y = -v.y
        return Particle(p, v)

    def energy(self):
        return self.vel.dot(self.vel)


def next_rand(x):
    return (x * 1103515245 + 12345) % 2147483648


def main():
    ps = []
    x = 1
    for i in range(1000):
        x = next_rand(x)
        px = x % 1000
        x = next_rand(x)
        py = x % 1000
        x = next_rand(x)
        vx = x % 11 - 5
        x = next_rand(x)
        vy = x % 11 - 5
        ps.append(Particle(Vec2(px, py), Vec2(vx, vy)))
    n = len(ps)
    check = 0
    for step in range(10000):
        for i in range(n):
            ps[i] = ps[i].step(1000, 1000)
        if step % 1000 == 0:
            for p in ps:
                check = (check * 31 + p.pos.x * 1000 + p.pos.y + p.energy()) % 1000000007
    print(check)


main()
