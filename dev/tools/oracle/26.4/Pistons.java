// MCV=26.4 dev/tools/oracle.sh Pistons src/gen/26.4/pistons.h build/pistons/pistons.bin
import java.io.*;
import java.nio.file.*;
import net.minecraft.core.BlockPos;
import net.minecraft.core.Direction;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.world.level.block.Block;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.piston.*;
import net.minecraft.world.level.block.state.properties.PistonType;
import net.minecraft.world.level.material.PushReaction;
import net.minecraft.world.phys.Vec3;

public class Pistons {
    static void table(Path path) throws Exception {
        var s = new StringBuilder("#pragma once\n// dev/tools/oracle/Pistons.java\nnamespace mc::piston {\n");
        for (var r : PushReaction.values()) s.append("constexpr int " + r.name() + " = " + r.ordinal() + ";\n");
        s.append("constexpr unsigned char reaction[] = {");
        for (var block : BuiltInRegistries.BLOCK) {
            var reaction = block.defaultBlockState().getPistonPushReaction();
            for (var state : block.getStateDefinition().getPossibleStates())
                if (state.getPistonPushReaction() != reaction) throw new AssertionError(state);
            if (BuiltInRegistries.BLOCK.getId(block) % 48 == 0) s.append("\n    ");
            s.append(reaction.ordinal() + ",");
        }
        s.append("\n};\nconstexpr int slime = " + Block.getId(Blocks.SLIME_BLOCK.defaultBlockState()));
        s.append(", honey = " + Block.getId(Blocks.HONEY_BLOCK.defaultBlockState()) + ";\n");
        s.append("struct Parts { int base, extended, moving, head, shortHead; };\nconstexpr Parts parts[2][6] = {\n");
        for (var type : PistonType.values()) {
            s.append("    {\n");
            for (var d : Direction.values()) {
                var base = (type == PistonType.STICKY ? Blocks.STICKY_PISTON : Blocks.PISTON).defaultBlockState().setValue(PistonBaseBlock.FACING,d);
                var moving = Blocks.MOVING_PISTON.defaultBlockState().setValue(MovingPistonBlock.FACING,d).setValue(MovingPistonBlock.TYPE,type);
                var head = Blocks.PISTON_HEAD.defaultBlockState().setValue(PistonHeadBlock.FACING,d).setValue(PistonHeadBlock.TYPE,type);
                s.append("        {" + Block.getId(base) + ", " + Block.getId(base.setValue(PistonBaseBlock.EXTENDED,true)) + ", " + Block.getId(moving) +
                    ", " + Block.getId(head) + ", " + Block.getId(head.setValue(PistonHeadBlock.SHORT,true)) + "},\n");
            }
            s.append("    },\n");
        }
        Files.writeString(path, s + "};\n}  // namespace mc::piston\n");
    }

    static void sample(DataOutput out, Direction d, int kind) throws Exception {
        var w = Physics.world();
        var p = new Physics.Player(Physics.mc, w, Physics.wire);
        Physics.mc.player = w.hit = p;
        boolean extending = kind < 5, source = kind == 4 || kind == 5;
        var pos = BlockPos.ZERO;
        var state = Blocks.MOVING_PISTON.defaultBlockState().setValue(MovingPistonBlock.FACING, d);
        var moved = switch (kind) {
            case 0, 6 -> Blocks.STONE.defaultBlockState();
            case 1, 7 -> Blocks.SLIME_BLOCK.defaultBlockState();
            case 2 -> Blocks.HONEY_BLOCK.defaultBlockState();
            case 3 -> Blocks.OAK_STAIRS.defaultBlockState();
            case 4 -> Blocks.PISTON_HEAD.defaultBlockState().setValue(PistonHeadBlock.FACING, d);
            default -> Blocks.STICKY_PISTON.defaultBlockState().setValue(PistonBaseBlock.FACING, d);
        };
        w.blocks.put(pos.asLong(), state);
        w.piston = new PistonMovingBlockEntity(pos, state, moved, d, extending, source);
        var movement = w.piston.getMovementDirection();
        var at = new Vec3(.5, 0, .5).relative(movement, -.1);
        boolean rider = kind == 2 && movement.getAxis().isHorizontal();
        if (rider) at = new Vec3(.5, .9375, .5).relative(movement, -1);
        if (movement == Direction.UP) at = new Vec3(.5, 0, .5);
        if (movement == Direction.DOWN) at = new Vec3(.5, 1 - (double)p.getBbHeight(), .5);
        p.setPos(at);
        p.setOnGround(rider);
        out.writeInt(Block.getId(moved)); out.writeInt(d.ordinal());
        out.writeBoolean(extending); out.writeBoolean(source);
        Physics.vec(out, at); out.writeBoolean(rider);
        for (int tick = 0; tick <= 2; ++tick) {
            var boxes = w.piston.getCollisionShape(w, pos).toAabbs();
            out.writeInt(boxes.size());
            for (var b : boxes) {
                Physics.vec(out, b.getMinPosition());
                Physics.vec(out, b.getMaxPosition());
            }
            if (tick == 2) break;
            w.time++;
            PistonMovingBlockEntity.tick(w, pos, state, w.piston);
            Physics.vec(out, p.position());
            Physics.vec(out, p.getDeltaMovement());
            out.writeBoolean(p.onGround());
        }
    }

    public static void main(String[] args) throws Exception {
        Stubs.fill();
        Physics.setup();
        table(Path.of(args[0]));
        var file = Path.of(args[1]);
        Files.createDirectories(file.getParent());
        try (var out = new DataOutputStream(Files.newOutputStream(file))) {
            for (var d : Direction.values()) for (int kind = 0; kind < 8; ++kind) sample(out,d,kind);
        }
        System.exit(0);
    }
}
