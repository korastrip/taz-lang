def sumsq(n):
    total = 0
    for i in range(1, n + 1):
        total += i * i
        if total > 1000000000000:
            total = total % 999999999989
    return total


def collatz(start):
    n = start
    steps = 0
    while n != 1:
        if n % 2 == 0:
            n = n // 2
        else:
            n = 3 * n + 1
        steps += 1
    return steps


def main():
    s = sumsq(20000000)
    best = 0
    bestn = 0
    for i in range(1, 300000):
        c = collatz(i)
        if c > best:
            best = c
            bestn = i
    print(s, bestn, best)


main()
