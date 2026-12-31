
N = 16
lines = ["TITLE \"WeatherGrade\"", f"LUT_3D_SIZE {N}", "DOMAIN_MIN 0.0 0.0 0.0", "DOMAIN_MAX 1.0 1.0 1.0"]
for bi in range(N):
    b = bi / (N - 1)
    for gi in range(N):
        g = gi / (N - 1)
        for ri in range(N):
            r = ri / (N - 1)
            lum = 0.2126 * r + 0.7152 * g + 0.0722 * b
            shadow = (1.0 - lum) ** 2
            high = lum ** 1.5
            rr = r + 0.055 * high - 0.030 * shadow
            gg = g + 0.015 * high - 0.010 * shadow
            bb = b - 0.040 * high + 0.065 * shadow
            def contrast(c):
                c = c + 0.07 * (c - 0.5) * (1.0 - abs(2.0 * c - 1.0))
                return min(max(c, 0.0), 1.0)
            lines.append(f"{contrast(rr):.5f} {contrast(gg):.5f} {contrast(bb):.5f}")
with open("assets/weather_grade.cube", "w", encoding="ascii") as f:
    f.write("\n".join(lines) + "\n")
print("wrote assets/weather_grade.cube", len(lines), "lines")
