fn main() {
    let mut parts: Vec<String> = Vec::new();
    let mut total: i64 = 0;
    for i in 0..1000000i64 {
        let s = format!("item-{}-{}", i, i % 97);
        total += s.len() as i64;
        parts.push(s);
    }
    let joined = parts.join(",");
    let bytes = joined.as_bytes();
    let mut h: i64 = 0;
    let n = bytes.len();
    for k in 0..n {
        h = (h * 31 + bytes[k] as i64) % 1000000007;
    }
    let mut acc = String::new();
    for _ in 0..20000 {
        acc = acc + "ab";
    }
    println!("{} {} {} {}", total, n, h, acc.len());
}
