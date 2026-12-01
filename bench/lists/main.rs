fn sieve(n: i64) -> i64 {
    let mut flags: Vec<bool> = Vec::new();
    for _ in 0..=n {
        flags.push(true);
    }
    flags[0] = false;
    flags[1] = false;
    let mut i: i64 = 2;
    while i * i <= n {
        if flags[i as usize] {
            let mut j = i * i;
            while j <= n {
                flags[j as usize] = false;
                j += i;
            }
        }
        i += 1;
    }
    let mut count: i64 = 0;
    for &f in flags.iter() {
        if f {
            count += 1;
        }
    }
    count
}

fn siftdown(a: &mut Vec<i64>, start: i64, end: i64) {
    let mut root = start;
    while root * 2 + 1 <= end {
        let mut child = root * 2 + 1;
        if child + 1 <= end && a[child as usize] < a[(child + 1) as usize] {
            child += 1;
        }
        if a[root as usize] < a[child as usize] {
            a.swap(root as usize, child as usize);
            root = child;
        } else {
            return;
        }
    }
}

fn heapsort(a: &mut Vec<i64>) {
    let n = a.len() as i64;
    let mut start = (n - 2) / 2;
    while start >= 0 {
        siftdown(a, start, n - 1);
        start -= 1;
    }
    let mut end = n - 1;
    while end > 0 {
        a.swap(end as usize, 0);
        end -= 1;
        siftdown(a, 0, end);
    }
}

fn main() {
    let primes = sieve(5000000);
    let m: i64 = 500000;
    let mut a: Vec<i64> = Vec::new();
    let mut x: i64 = 42;
    for _ in 0..m {
        x = (x * 1103515245 + 12345) % 2147483648;
        a.push(x % 1000000);
    }
    heapsort(&mut a);
    let mut sorted = true;
    let mut check: i64 = 0;
    for k in 0..m as usize {
        if k > 0 && a[k - 1] > a[k] {
            sorted = false;
        }
        check = (check * 31 + a[k]) % 1000000007;
    }
    println!("{} {} {} {} {}", primes, sorted, check, a[0], a[(m - 1) as usize]);
}
