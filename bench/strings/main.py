def main():
    parts = []
    total = 0
    for i in range(1000000):
        s = f"item-{i}-{i % 97}"
        total += len(s)
        parts.append(s)
    joined = ",".join(parts)
    data = joined.encode()
    h = 0
    n = len(data)
    for k in range(n):
        h = (h * 31 + data[k]) % 1000000007
    acc = ""
    for i in range(20000):
        acc = acc + "ab"
    print(total, n, h, len(acc))


main()
