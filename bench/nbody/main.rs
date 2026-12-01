#[derive(Clone, Copy)]
struct Body {
    x: f64,
    y: f64,
    z: f64,
    vx: f64,
    vy: f64,
    vz: f64,
    mass: f64,
}

fn body(x: f64, y: f64, z: f64, vx: f64, vy: f64, vz: f64, mass: f64) -> Body {
    Body { x, y, z, vx, vy, vz, mass }
}

fn planets() -> Vec<Body> {
    let pi = 3.141592653589793;
    let solar = 4.0 * pi * pi;
    let dpy = 365.24;
    let mut bodies: Vec<Body> = Vec::new();
    bodies.push(body(0.0, 0.0, 0.0, 0.0, 0.0, 0.0, solar));
    bodies.push(body(
        4.84143144246472090e+00, -1.16032004402742839e+00, -1.03622044471123109e-01,
        1.66007664274403694e-03 * dpy, 7.69901118419740425e-03 * dpy, -6.90460016972063023e-05 * dpy,
        9.54791938424326609e-04 * solar));
    bodies.push(body(
        8.34336671824457987e+00, 4.12479856412430479e+00, -4.03523417114321381e-01,
        -2.76742510726862411e-03 * dpy, 4.99852801234917238e-03 * dpy, 2.30417297573763929e-05 * dpy,
        2.85885980666130812e-04 * solar));
    bodies.push(body(
        1.28943695621391310e+01, -1.51111514016986312e+01, -2.23307578892655734e-01,
        2.96460137564761618e-03 * dpy, 2.37847173959480950e-03 * dpy, -2.96589568540237556e-05 * dpy,
        4.36624404335156298e-05 * solar));
    bodies.push(body(
        1.53796971148509165e+01, -2.59193146099879641e+01, 1.79258772950371181e-01,
        2.68067772490389322e-03 * dpy, 1.62824170038242295e-03 * dpy, -9.51592254519715870e-05 * dpy,
        5.15138902046611451e-05 * solar));
    bodies
}

fn offset(bodies: &mut Vec<Body>) {
    let (mut px, mut py, mut pz) = (0.0, 0.0, 0.0);
    for b in bodies.iter() {
        px += b.vx * b.mass;
        py += b.vy * b.mass;
        pz += b.vz * b.mass;
    }
    let mut sun = bodies[0];
    let solar = sun.mass;
    sun.vx = -px / solar;
    sun.vy = -py / solar;
    sun.vz = -pz / solar;
    bodies[0] = sun;
}

fn energy(bodies: &Vec<Body>) -> f64 {
    let mut e = 0.0;
    let n = bodies.len();
    for i in 0..n {
        let b = bodies[i];
        e += 0.5 * b.mass * (b.vx * b.vx + b.vy * b.vy + b.vz * b.vz);
        for j in i + 1..n {
            let c = bodies[j];
            let dx = b.x - c.x;
            let dy = b.y - c.y;
            let dz = b.z - c.z;
            e -= b.mass * c.mass / (dx * dx + dy * dy + dz * dz).sqrt();
        }
    }
    e
}

fn advance(bodies: &mut Vec<Body>, dt: f64) {
    let n = bodies.len();
    for i in 0..n {
        let mut bi = bodies[i];
        for j in i + 1..n {
            let mut bj = bodies[j];
            let dx = bi.x - bj.x;
            let dy = bi.y - bj.y;
            let dz = bi.z - bj.z;
            let d2 = dx * dx + dy * dy + dz * dz;
            let mag = dt / (d2 * d2.sqrt());
            let mi = bi.mass * mag;
            let mj = bj.mass * mag;
            bi.vx -= dx * mj;
            bi.vy -= dy * mj;
            bi.vz -= dz * mj;
            bj.vx += dx * mi;
            bj.vy += dy * mi;
            bj.vz += dz * mi;
            bodies[j] = bj;
        }
        bodies[i] = bi;
    }
    for i in 0..n {
        let mut b = bodies[i];
        b.x += dt * b.vx;
        b.y += dt * b.vy;
        b.z += dt * b.vz;
        bodies[i] = b;
    }
}

fn main() {
    let mut bodies = planets();
    offset(&mut bodies);
    let e0 = energy(&bodies);
    for _ in 0..1000000 {
        advance(&mut bodies, 0.01);
    }
    let e1 = energy(&bodies);
    println!("{} {}", (e0 * 1000000000.0) as i64, (e1 * 1000000000.0) as i64);
}
