package main

import "fmt"

func sieve(n int64) int64 {
	flags := []bool{}
	for i := int64(0); i <= n; i++ {
		flags = append(flags, true)
	}
	flags[0] = false
	flags[1] = false
	for i := int64(2); i*i <= n; i++ {
		if flags[i] {
			for j := i * i; j <= n; j += i {
				flags[j] = false
			}
		}
	}
	var count int64
	for _, f := range flags {
		if f {
			count++
		}
	}
	return count
}

func siftdown(a []int64, start, end int64) {
	root := start
	for root*2+1 <= end {
		child := root*2 + 1
		if child+1 <= end && a[child] < a[child+1] {
			child++
		}
		if a[root] < a[child] {
			a[root], a[child] = a[child], a[root]
			root = child
		} else {
			return
		}
	}
}

func heapsort(a []int64) {
	n := int64(len(a))
	for start := (n - 2) / 2; start >= 0; start-- {
		siftdown(a, start, n-1)
	}
	for end := n - 1; end > 0; {
		a[end], a[0] = a[0], a[end]
		end--
		siftdown(a, 0, end)
	}
}

func main() {
	primes := sieve(5000000)
	m := int64(500000)
	a := []int64{}
	x := int64(42)
	for k := int64(0); k < m; k++ {
		x = (x*1103515245 + 12345) % 2147483648
		a = append(a, x%1000000)
	}
	heapsort(a)
	sorted := true
	var check int64
	for k := int64(0); k < m; k++ {
		if k > 0 && a[k-1] > a[k] {
			sorted = false
		}
		check = (check*31 + a[k]) % 1000000007
	}
	fmt.Println(primes, sorted, check, a[0], a[m-1])
}
