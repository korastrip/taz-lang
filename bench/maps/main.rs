use std::collections::HashMap;

// Same operations as main.tz: contains_key, then get, then insert.
// std HashMap (SipHash): the default, idiomatic choice.
fn main() {
    let mut counts: HashMap<String, i64> = HashMap::new();
    let mut distinct: i64 = 0;
    let mut x: i64 = 7;
    for _ in 0..1000000 {
        x = (x * 1103515245 + 12345) % 2147483648;
        let w = format!("w{}", x % 20000);
        if counts.contains_key(&w) {
            let c = counts[&w];
            counts.insert(w, c + 1);
        } else {
            counts.insert(w, 1);
            distinct += 1;
        }
    }
    let mut check: i64 = 0;
    for k in 0..20000i64 {
        let w = format!("w{}", k);
        if counts.contains_key(&w) {
            check = (check * 31 + counts[&w]) % 1000000007;
        }
    }
    let mut squares: HashMap<i64, i64> = HashMap::new();
    for i in 0..500000i64 {
        squares.insert(i * 7919 % 1000003, i);
    }
    let mut hits: i64 = 0;
    let mut sum: i64 = 0;
    for i in 0..1000000i64 {
        if squares.contains_key(&i) {
            hits += 1;
            sum += squares[&i];
        }
    }
    println!("{} {} {} {}", distinct, check, hits, sum);
}
