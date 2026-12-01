def sieve(n):
    flags = []
    for i in range(n + 1):
        flags.append(True)
    flags[0] = False
    flags[1] = False
    i = 2
    while i * i <= n:
        if flags[i]:
            j = i * i
            while j <= n:
                flags[j] = False
                j += i
        i += 1
    count = 0
    for f in flags:
        if f:
            count += 1
    return count


def siftdown(a, start, end):
    root = start
    while root * 2 + 1 <= end:
        child = root * 2 + 1
        if child + 1 <= end and a[child] < a[child + 1]:
            child += 1
        if a[root] < a[child]:
            t = a[root]
            a[root] = a[child]
            a[child] = t
            root = child
        else:
            return


def heapsort(a):
    n = len(a)
    start = (n - 2) // 2
    while start >= 0:
        siftdown(a, start, n - 1)
        start -= 1
    end = n - 1
    while end > 0:
        t = a[end]
        a[end] = a[0]
        a[0] = t
        end -= 1
        siftdown(a, 0, end)


def main():
    primes = sieve(5000000)
    m = 500000
    a = []
    x = 42
    for k in range(m):
        x = (x * 1103515245 + 12345) % 2147483648
        a.append(x % 1000000)
    heapsort(a)
    is_sorted = True
    check = 0
    for k in range(m):
        if k > 0 and a[k - 1] > a[k]:
            is_sorted = False
        check = (check * 31 + a[k]) % 1000000007
    print(primes, "true" if is_sorted else "false", check, a[0], a[m - 1])


main()
