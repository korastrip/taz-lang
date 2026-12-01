def main():
    counts = {}
    distinct = 0
    x = 7
    for i in range(1000000):
        x = (x * 1103515245 + 12345) % 2147483648
        w = f"w{x % 20000}"
        if w in counts:
            counts[w] = counts[w] + 1
        else:
            counts[w] = 1
            distinct += 1
    check = 0
    for k in range(20000):
        w = f"w{k}"
        if w in counts:
            check = (check * 31 + counts[w]) % 1000000007
    squares = {}
    for i in range(500000):
        squares[i * 7919 % 1000003] = i
    hits = 0
    total = 0
    for i in range(1000000):
        if i in squares:
            hits += 1
            total += squares[i]
    print(distinct, check, hits, total)


main()
