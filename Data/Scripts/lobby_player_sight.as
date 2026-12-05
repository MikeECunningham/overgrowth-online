bool PlayerSeesOpponent(MovementObject@ viewer, MovementObject@ enemy) {
    vec3 eyes = viewer.position + vec3(0,0.48f,0), target = enemy.position + vec3(0,0.36f,0);
    vec3 delta = target - eyes;
    float ds = length_squared(delta);
    if (ds > 34.0f*34.0f) return false;
    if (ds > 3.0f*3.0f && dot(viewer.GetViewFacing(), normalize(delta)) < 0.15f) return false;
    return distance_squared(col.GetRayCollision(eyes, target), target) < 0.025f;
}
