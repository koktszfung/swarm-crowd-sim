import numpy as np
import matplotlib.pyplot as plt


a = 5
plt.figure(figsize=(8, 8))
for dy in [-1, 0, 1]:
    for dx in [-1, 0, 1]:
        if dx == dy == 0:
            continue
        for cy in [-1, 0, 1]:
            for cx in [-1, 0, 1]:
                plt.plot(dx*a + cx, dy*a + cy, ls="none", marker="o", ms=25, mew=5, c="k", mfc="none")
                # if dx == dy == 0:
                #     continue
                # if cx == dx == 0 and cy != dy or cy == dy == 0 and cx != dx:
                #     pass
                # elif dx == cx or dy == cy:
                #     plt.plot(dx*a + cx, dy*a + cy, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)

        # if dx == -1 or dy == -1:
        #     plt.plot(dx*a - 1, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        # if dx == -1 or dy == +1:
        #     plt.plot(dx*a - 1, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        # if dx == +1 or dy == -1:
        #     plt.plot(dx*a + 1, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        # if dx == +1 or dy == +1:
        #     plt.plot(dx*a + 1, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)

        if dy == -1:
            plt.plot(dx*a + 0, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a - 1, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a + 1, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        if dy == +1:
            plt.plot(dx*a + 0, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a - 1, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a + 1, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        if dx == -1:
            plt.plot(dx*a - 1, dy*a + 0, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a - 1, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a - 1, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        if dx == +1:
            plt.plot(dx*a + 1, dy*a + 0, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a + 1, dy*a - 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
            plt.plot(dx*a + 1, dy*a + 1, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)

        # cxys = [(dx, dy)]
        # if dx == 0:
        #     cxys.append(( 1, dy))
        #     cxys.append((-1, dy))
        # elif dy == 0:
        #     cxys.append((dx,  1))
        #     cxys.append((dx, -1))
        # else:
        #     cxys.append(( 0, dy))
        #     cxys.append((dx,  0))
        # for (cx, cy) in cxys:
        #     plt.plot(dx*a + cx, dy*a + cy, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)

        # plt.plot(dx*a + dx, dy*a + dy, ls="none", marker="o", ms=25, mew=5, c="k", mfc=None)
        # if dx == 0:
        #     plt.plot(dx*a +  1, dy*a + dy, ls="none", marker="o", ms=25, mew=5, c="r", mfc=None)
        #     plt.plot(dx*a + -1, dy*a + dy, ls="none", marker="o", ms=25, mew=5, c="r", mfc=None)
        # elif dy == 0:
        #     plt.plot(dx*a + dx, dy*a +  1, ls="none", marker="o", ms=25, mew=5, c="b", mfc=None)
        #     plt.plot(dx*a + dx, dy*a + -1, ls="none", marker="o", ms=25, mew=5, c="b", mfc=None)
        # else:
        #     plt.plot(dx*a +  0, dy*a + dy, ls="none", marker="o", ms=25, mew=5, c="g", mfc=None)
        #     plt.plot(dx*a + dx, dy*a +  0, ls="none", marker="o", ms=25, mew=5, c="g", mfc=None)

plt.tight_layout()
plt.show()
