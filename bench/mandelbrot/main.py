def main():
    w = 1000
    h = 1000
    maxit = 50
    total = 0
    for py in range(h):
        ci = float(py) * 2.0 / float(h) - 1.0
        for px in range(w):
            cr = float(px) * 3.0 / float(w) - 2.0
            zr = 0.0
            zi = 0.0
            zr2 = 0.0
            zi2 = 0.0
            i = 0
            while i < maxit and zr2 + zi2 <= 4.0:
                zri = zr * zi
                zi = zri + zri + ci
                zr = zr2 - zi2 + cr
                zr2 = zr * zr
                zi2 = zi * zi
                i += 1
            total += i
    print(total)


main()
