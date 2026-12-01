#[derive(Clone, Copy)]
struct Vec2 {
    x: i64,
    y: i64,
}

#[derive(Clone, Copy)]
struct Particle {
    pos: Vec2,
    vel: Vec2,
}

impl Vec2 {
    fn add(self, o: Vec2) -> Vec2 {
        Vec2 { x: self.x + o.x, y: self.y + o.y }
    }

    fn dot(self, o: Vec2) -> i64 {
        self.x * o.x + self.y * o.y
    }
}

impl Particle {
    fn step(self, w: i64, h: i64) -> Particle {
        let mut p = self.pos.add(self.vel);
        let mut v = self.vel;
        if p.x < 0 {
            p.x = -p.x;
            v.x = -v.x;
        }
        if p.x >= w {
            p.x = 2 * (w - 1) - p.x;
            v.x = -v.x;
        }
        if p.y < 0 {
            p.y = -p.y;
            v.y = -v.y;
        }
        if p.y >= h {
            p.y = 2 * (h - 1) - p.y;
            v.y = -v.y;
        }
        Particle { pos: p, vel: v }
    }

    fn energy(self) -> i64 {
        self.vel.dot(self.vel)
    }
}

fn next(x: i64) -> i64 {
    (x * 1103515245 + 12345) % 2147483648
}

fn main() {
    let mut ps: Vec<Particle> = Vec::new();
    let mut x: i64 = 1;
    for _ in 0..1000 {
        x = next(x);
        let px = x % 1000;
        x = next(x);
        let py = x % 1000;
        x = next(x);
        let vx = x % 11 - 5;
        x = next(x);
        let vy = x % 11 - 5;
        ps.push(Particle { pos: Vec2 { x: px, y: py }, vel: Vec2 { x: vx, y: vy } });
    }
    let n = ps.len();
    let mut check: i64 = 0;
    for step in 0..10000 {
        for i in 0..n {
            ps[i] = ps[i].step(1000, 1000);
        }
        if step % 1000 == 0 {
            for p in ps.iter() {
                check = (check * 31 + p.pos.x * 1000 + p.pos.y + p.energy()) % 1000000007;
            }
        }
    }
    println!("{}", check);
}
