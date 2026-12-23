"""Tiny rotation helpers. Right handed, Y up, character faces +Z (glTF convention)."""
import numpy as np

def _axis(i, deg):
    a = np.radians(deg); c, s = np.cos(a), np.sin(a)
    m = np.eye(3); j, k = (i + 1) % 3, (i + 2) % 3
    m[j, j] = c; m[k, k] = c; m[j, k] = -s; m[k, j] = s
    return m
def rx(d): return _axis(0, d)      # + = nose down
def ry(d): return _axis(1, d)      # + = turn to its left
def rz(d): return _axis(2, d)
def euler(yaw, pitch, roll): return ry(yaw) @ rx(pitch) @ rz(roll)

def arc(a, b):
    """Shortest rotation taking direction a to direction b."""
    a = a / (np.linalg.norm(a) + 1e-9); b = b / (np.linalg.norm(b) + 1e-9)
    v = np.cross(a, b); c = float(a @ b)
    if c < -0.9999:
        p = np.cross(a, [1, 0, 0]); p = p if p @ p > 1e-6 else np.cross(a, [0, 0, 1])
        p = p / np.linalg.norm(p); return 2 * np.outer(p, p) - np.eye(3)
    k = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + k + k @ k / (1 + c)

def mat_to_quat(m):
    """3x3 -> xyzw"""
    t = np.trace(m)
    if t > 0:
        s = np.sqrt(t + 1) * 2
        q = [(m[2, 1] - m[1, 2]) / s, (m[0, 2] - m[2, 0]) / s, (m[1, 0] - m[0, 1]) / s, s / 4]
    else:
        i = int(np.argmax(np.diag(m))); j, k = (i + 1) % 3, (i + 2) % 3
        s = np.sqrt(max(m[i, i] - m[j, j] - m[k, k] + 1, 1e-12)) * 2
        q = [0, 0, 0, (m[k, j] - m[j, k]) / s]
        q[i] = s / 4; q[j] = (m[j, i] + m[i, j]) / s; q[k] = (m[k, i] + m[i, k]) / s
    q = np.array(q); return q / np.linalg.norm(q)

def quat_to_mat(q):
    x, y, z, w = np.asarray(q, float) / np.linalg.norm(q)
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])

def two_bone(a, target, l1, l2, pole, max_stretch=1.35):
    """Analytic IK. Returns (elbow, end). Limbs may stretch a little: it is a plush toy."""
    d = target - a; L = np.linalg.norm(d) + 1e-9; u = d / L
    s = float(np.clip(L / ((l1 + l2) * 0.995), 1.0, max_stretch)); l1 *= s; l2 *= s
    L = float(np.clip(L, abs(l1 - l2) + 1e-4, (l1 + l2) * 0.9999))
    x = (l1 * l1 - l2 * l2 + L * L) / (2 * L); h = np.sqrt(max(l1 * l1 - x * x, 0))
    p = pole - u * (pole @ u); p = p / (np.linalg.norm(p) + 1e-9)
    return a + u * x + p * h, a + u * L
