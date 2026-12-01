fn sumsq(n: i64) -> i64 {
    let mut total: i64 = 0;
    for i in 1..=n {
        total += i * i;
        if total > 1000000000000 {
            total = total % 999999999989;
        }
    }
    total
}

fn collatz(start: i64) -> i64 {
    let mut n = start;
    let mut steps: i64 = 0;
    while n != 1 {
        if n % 2 == 0 {
            n = n / 2;
        } else {
            n = 3 * n + 1;
        }
        steps += 1;
    }
    steps
}

fn main() {
    let s = sumsq(20000000);
    let mut best: i64 = 0;
    let mut bestn: i64 = 0;
    for i in 1..300000 {
        let c = collatz(i);
        if c > best {
            best = c;
            bestn = i;
        }
    }
    println!("{} {} {}", s, bestn, best);
}
