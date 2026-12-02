import numpy as np
import matplotlib.pyplot as plt


# def draw_thick_line(grid, x0, y0, x1, y1, thickness):
#     """
#     Draw a thick line on the grid from (x0, y0) to (x1, y1) with given thickness.
#     Sets pixels to 1 for the line.
#     """
#     dx = abs(x1 - x0)
#     dy = abs(y1 - y0)
#     sx = 1 if x0 < x1 else -1
#     sy = 1 if y0 < y1 else -1
#     err = dx - dy
#     x, y = x0, y0
#     offset_start = -((thickness - 1) // 2)
#     offset_end = (thickness // 2)
#     while True:
#         # Set pixels in a square around (x, y), centered
#         grid[
#             max(0, y + offset_start):min(grid.shape[0], y + offset_end + 1),
#             max(0, x + offset_start):min(grid.shape[1], x + offset_end + 1)
#         ] = 1
#         if x == x1 and y == y1:
#             break
#         e2 = 2 * err
#         if e2 > -dy:
#             err -= dy
#             x += sx
#         if e2 < dx:
#             err += dx
#             y += sy

#     grid[y0, x0] = -1
#     grid[y1, x1] = -1

# for i in range(0, 30):
#     grid = np.zeros((30, 30))
#     x0, y0, x1, y1 = i, 8, 7, 13
#     draw_thick_line(grid, x0, y0, x1, y1, 3)
#     plt.imshow(grid)
#     plt.plot((x0, x1), (y0, y1))
#     plt.show()



# def draw_thick_line(grid, x0, y0, x1, y1, c):
#     """
#     Draw a thick line on the grid from (x0, y0) to (x1, y1) with given thickness.
#     Sets pixels to 1 for the line.
#     """
#     dx = abs(x1 - x0)
#     dy = abs(y1 - y0)
#     sx = 1 if x0 < x1 else -1
#     sy = 1 if y0 < y1 else -1
#     err = dx - dy
#     x, y = x0, y0
#     while True:
#         # Set pixels in a square around (x, y), centered
#         grid[
#             # max(0, y-1):min(grid.shape[0], y + 2),
#             # max(0, x-1):min(grid.shape[1], x + 2)
#             max(0, y-1):min(grid.shape[0], y+1 + 1),
#             max(0, x-1):min(grid.shape[1], x+1 + 1)
#         ] += c
#         if x == x1 and y == y1:
#             break
#         e2 = 2 * err
#         if e2 > -dy:
#             err -= dy
#             x += sx
#         if e2 < dx:
#             err += dx
#             y += sy

#     # grid[y0, x0] = -1
#     # grid[y1, x1] = -1

# for i in range(0, 30, 3):
#     grid = np.zeros((30, 30))
#     x0, y0, x1, y1 = i, 8, 7, 13
#     draw_thick_line(grid, x0, y0,   x1, y1, 1)
#     plt.imshow(grid)
#     plt.plot((x0, x1), (y0, y1))
#     plt.show()




# def draw_thick_line(grid, x0, y0, x1, y1, c):
#     """
#     Draw a thick line on the grid from (x0, y0) to (x1, y1) with given thickness.
#     Sets pixels to 1 for the line.
#     """
#     dx = abs(x1 - x0)
#     dy = abs(y1 - y0)
#     sx = 1 if x0 < x1 else -1
#     sy = 1 if y0 < y1 else -1
#     err = dx - dy
#     x, y = x0, y0

#     grid[min(grid.shape[0], max(0, y-1)):min(grid.shape[0], max(0, y+2)), min(grid.shape[1], max(0, x-1)):min(grid.shape[1], max(0, x+2))] += c
#     # grid[y, x] = -1
#     while True:
#         vx, vy = 0, 0

#         # Set pixels in a square around (x, y), centered
#         if x == x1 and y == y1:
#             break
#         e2 = 2 * err
#         if e2 > -dy:
#             err -= dy
#             vx += sx
#         if e2 < dx:
#             err += dx
#             vy += sy
#         x += vx
#         y += vy

#         cxys = [(vx, vy)]
#         if vx == 0:
#             cxys.append(( 1, vy))
#             cxys.append((-1, vy))
#         elif vy == 0:
#             cxys.append((vx,  1))
#             cxys.append((vx, -1))
#         else:
#             cxys.append(( 0, vy))
#             cxys.append((vx,  0))
#             cxys.append((-vx,vy))
#             cxys.append((vx,-vy))
#         for (cx, cy) in cxys:
#             grid[min(grid.shape[0], max(0, y + cy)), min(grid.shape[1], max(0, x + cx))] += c
        
#         # grid[y, x] = -1
#     # grid[y0, x0] = -1
#     # grid[y1, x1] = -1

# for i in range(0, 30, 1):
#     grid = np.zeros((30, 30))
#     x0, y0, x1, y1 = i, 5, 7, 13
#     draw_thick_line(grid, x0, y0,   x1, y1, 1)
#     plt.imshow(grid)
#     plt.plot((x0, x1), (y0, y1))
#     plt.show()





def draw_thick_line(grid, x0, y0, x1, y1, c):
    """
    Draw a thick line on the grid from (x0, y0) to (x1, y1) with given thickness.
    Sets pixels to 1 for the line.
    """
    dx = abs(x1 - x0)
    dy = abs(y1 - y0)
    sx = 1 if x0 < x1 else -1
    sy = 1 if y0 < y1 else -1
    err = dx - dy
    x, y = x0, y0

    grid[min(grid.shape[0], max(0, y-1)):min(grid.shape[0], max(0, y+2)), min(grid.shape[1], max(0, x-1)):min(grid.shape[1], max(0, x+2))] += c

    while x != x1 or y != y1:
        vx, vy = 0, 0
        e2 = 2 * err
        if e2 > -dy:
            err -= dy
            vx += sx
        if e2 < dx:
            err += dx
            vy += sy
        x += vx
        y += vy

        cxys = [(vx, vy)]
        if vx == 0:                #  #+#   o
            cxys.append(( 1, vy))  #   |    |
            cxys.append((-1, vy))  #   o   #+#
        elif vy == 0:              #  
            cxys.append((vx,  1))  #    #  #  
            cxys.append((vx, -1))  #  o-+  +-o
        else:                      #    #  #  
            cxys.append(( 0, vy))  #  
            cxys.append((vx,  0))  #  ##+  +##
            cxys.append((-vx,vy))  #   /#  #\ 
            cxys.append((vx,-vy))  #  o #  # o
        for (cx, cy) in cxys:
            grid[min(grid.shape[0], max(0, y + cy)), min(grid.shape[1], max(0, x + cx))] += c

for i in range(0, 30, 1):
    grid = np.zeros((30, 30))
    x0, y0, x1, y1 = i, 5, 7, 13
    draw_thick_line(grid, x0, y0, x1, y1, 1)
    plt.imshow(grid)
    plt.plot((x0, x1), (y0, y1))
    plt.show()
