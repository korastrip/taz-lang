fn main() {
    let w: i64 = 1000;
    let h: i64 = 1000;
    let maxit: i64 = 50;
    let mut total: i64 = 0;
    for py in 0..h {
        let ci = py as f64 * 2.0 / h as f64 - 1.0;
        for px in 0..w {
            let cr = px as f64 * 3.0 / w as f64 - 2.0;
            let mut zr = 0.0f64;
            let mut zi = 0.0f64;
            let mut zr2 = 0.0f64;
            let mut zi2 = 0.0f64;
            let mut i: i64 = 0;
            while i < maxit && zr2 + zi2 <= 4.0 {
                let zri = zr * zi;
                zi = zri + zri + ci;
                zr = zr2 - zi2 + cr;
                zr2 = zr * zr;
                zi2 = zi * zi;
                i += 1;
            }
            total += i;
        }
    }
    println!("{}", total);
}
