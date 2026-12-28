import net.minecraft.world.level.block.Blocks;  // 같은 폴더의 도구와 이름이 겹쳐 콕 집어 가져온다
import java.io.BufferedWriter;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.StringJoiner;
import net.minecraft.SharedConstants;
import net.minecraft.core.*;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.tags.*;
import net.minecraft.world.effect.MobEffect;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.decoration.ArmorStand;
import net.minecraft.world.level.EmptyBlockGetter;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.block.state.properties.Property;
import net.minecraft.world.level.material.FlowingFluid;
import net.minecraft.world.phys.Vec3;
import net.minecraft.world.phys.shapes.*;

/** dev/tools/oracle.sh BlockPhysics data/block_physics.tsv */
public class BlockPhysics {
    static final Map<String, Integer> shapes = new LinkedHashMap<>();

    static <T extends Comparable<T>> String property(BlockState s, Property<T> p) {
        return p.getName() + "=" + p.getName(s.getValue(p));
    }

    // 상자 순서까지 같은 모양은 한 번만 저장한다.
    static int shape(VoxelShape shape) {
        var boxes = new StringJoiner(";");
        var edges = new HashSet<Double>();
        for (var b : shape.toAabbs()) {
            boxes.add(b.minX + "," + b.minY + "," + b.minZ + "," + b.maxX + "," + b.maxY + "," + b.maxZ);
            edges.add(b.minY);
            edges.add(b.maxY);
        }
        // 합쳐진 상자에서 사라진 격자 경계도 발을 올릴 높이 후보가 된다.
        var extra = new StringJoiner(",");
        if (!shape.isEmpty()) for (double y : shape.getCoords(Direction.Axis.Y))
            if (!edges.contains(y)) extra.add(Double.toString(y));
        String key = boxes + (extra.length() == 0 ? "" : "\t" + extra);
        return shapes.computeIfAbsent(key, k -> shapes.size());
    }

    // 월드를 만들지 않고 블록이 실제로 넘기는 감속 벡터를 받는다.
    static class Probe extends ArmorStand {
        BlockState inside;
        Vec3 stuck;
        Probe() { super(EntityTypes.ARMOR_STAND, null); }
        @Override public Holder<EntityType<?>> typeHolder() { return EntityTypes.PLAYER.builtInRegistryHolder(); }
        @Override public boolean hasEffect(Holder<MobEffect> effect) { return false; }
        @Override public BlockState getInBlockState() { return inside; }
        @Override public void makeStuckInBlock(BlockState state, Vec3 speed) { stuck = speed; }
        Vec3 multiplier(BlockState state) {
            inside = state;
            stuck = null;
            state.entityInside(null, BlockPos.ZERO, this, InsideBlockEffectApplier.NOOP, true);
            if (stuck == null || stuck.x != stuck.z) throw new IllegalStateException(state.toString());
            return stuck;
        }
    }

    static String row(int id, BlockState s, Probe probe, int falling) {
        var level = EmptyBlockGetter.INSTANCE;
        var pos = BlockPos.ZERO;
        var sides = List.of(Direction.NORTH, Direction.EAST, Direction.SOUTH, Direction.WEST);
        Block b = s.getBlock();
        var fs = s.getFluidState();
        int fluid = fs.is(FluidTags.WATER) ? 1 : fs.is(FluidTags.LAVA) ? 2 : 0;
        if ((fluid == 0) != fs.isEmpty()) throw new IllegalStateException(fs.toString());
        int flags = 0;
        if (s.isAir()) flags |= 1;
        if (s.isSuffocating(level, pos)) flags |= 1 << 1;
        if (s.hasLargeCollisionShape()) flags |= 1 << 2;
        if (s.is(BlockTags.CLIMBABLE)) flags |= 1 << 3;
        if (s.is(BlockTags.CAN_GLIDE_THROUGH)) flags |= 1 << 4;
        if (s.is(BlockTags.SUPPRESSES_BOUNCE)) flags |= 1 << 5;
        if (s.is(BlockTags.FENCES)) flags |= 1 << 6;
        if (s.is(BlockTags.WALLS) || b instanceof FenceGateBlock) flags |= 1 << 7;
        int facing = 0;
        if (s.is(Blocks.LADDER)) {
            flags |= 1 << 8;
            facing = sides.indexOf(s.getValue(LadderBlock.FACING));
        }
        if (b instanceof TrapDoorBlock && s.getValue(TrapDoorBlock.OPEN)) {
            flags |= 1 << 9;
            facing = sides.indexOf(s.getValue(TrapDoorBlock.FACING));
        }
        int alt = 0;
        if (s.is(Blocks.SCAFFOLDING)) {
            flags |= 1 << 10;
            alt = shape(s.getCollisionShape(level, pos, CollisionContext.positionContext(0.5)));
        }
        if (s.is(Blocks.POWDER_SNOW)) {
            flags |= 1 << 11;
            alt = falling;
        }
        if (s.is(Blocks.MOVING_PISTON)) flags |= 1 << 12;
        if (b instanceof SlimeBlock) flags |= 1 << 13;
        if (b instanceof HoneyBlock) flags |= 1 << 14;
        if (s.is(Blocks.BUBBLE_COLUMN)) flags |= 1 << (s.getValue(BubbleColumnBlock.DRAG_DOWN) ? 16 : 15);
        if (s.is(Blocks.WATER)) flags |= 1 << 17;
        if (s.is(BlockTags.SOUL_SPEED_BLOCKS)) flags |= 1 << 18;
        if (s.is(BlockTags.BLOCKS_FLUID_FLOW)) flags |= 1 << 19;
        if (fluid != 0 && fs.getValue(FlowingFluid.FALLING)) flags |= 1 << 20;
        if (b instanceof WebBlock) flags |= 1 << 21;
        if (b instanceof SweetBerryBushBlock) flags |= 1 << 22;
        var collision = s.getCollisionShape(level, pos);
        if (!collision.isEmpty() && s.hasOffsetFunction()) {
            if (b instanceof BambooStalkBlock) flags |= 1 << 23;
            else if (b instanceof SpeleothemBlock) flags |= 1 << 24;
            else throw new IllegalStateException(s.toString());
            collision = collision.move(s.getOffset(pos).scale(-1));
        }
        // 플레이어의 낙하 판정에서는 엔드 포털과 관문도 같은 역할이다.
        if (s.is(BlockTags.FALL_DAMAGE_RESETTING) || s.is(Blocks.END_GATEWAY) || s.is(Blocks.END_PORTAL)) flags |= 1 << 25;
        if (fs.isSource()) flags |= 1 << 26;
        int faces = s.isFaceSturdy(level, pos, Direction.DOWN) ? 16 : 0;
        if (!(b instanceof IceBlock)) for (int i = 0; i < 4; ++i)
            if (s.isFaceSturdy(level, pos, sides.get(i))) faces |= 1 << i;
        Vec3 stuck = b instanceof WebBlock || b instanceof SweetBerryBushBlock || b instanceof PowderSnowBlock
            ? probe.multiplier(s) : Vec3.ZERO;
        return id + "\t" + shape(collision) + "\t" + alt + "\t" + flags + "\t" + b.getFriction() + "\t" + b.getSpeedFactor()
            + "\t" + b.getJumpFactor() + "\t" + (double)b.getBounceRestitution() + "\t" + fluid + "\t" + fs.getOwnHeight()
            + "\t" + faces + "\t" + facing + "\t" + stuck.x + "\t" + stuck.y;
    }

    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var packs = ServerPacksSource.createVanillaTrustedRepository();
        packs.reload();
        packs.setSelected(List.of("vanilla"));
        try (var resources = new MultiPackResourceManager(PackType.SERVER_DATA, packs.openAllSelected())) {
            TagLoader.loadTagsForExistingRegistries(resources, RegistryAccess.fromRegistryOfRegistries(BuiltInRegistries.REGISTRY))
                .forEach(tags -> tags.apply());
        }
        if (!Blocks.LADDER.defaultBlockState().is(BlockTags.CLIMBABLE)) throw new IllegalStateException("태그 누락");
        var unsafe = Class.forName("sun.misc.Unsafe");
        var field = unsafe.getDeclaredField("theUnsafe");
        field.setAccessible(true);
        var probe = (Probe)unsafe.getMethod("allocateInstance", Class.class).invoke(field.get(null), Probe.class);
        var powder = PowderSnowBlock.class.getDeclaredField("FALLING_COLLISION_SHAPE");
        powder.setAccessible(true);
        shape(Shapes.empty());
        shape(Shapes.block());
        int falling = shape((VoxelShape)powder.get(null));
        var rows = new ArrayList<String>();
        try (var ids = Files.newBufferedReader(Path.of("data/block_states.tsv"))) {
            for (var state : Block.BLOCK_STATE_REGISTRY) {
                int id = Block.getId(state);
                String line = ids.readLine();
                var props = new StringJoiner(",");
                for (var p : state.getProperties()) props.add(property(state, p));
                String key = id + "\t" + BuiltInRegistries.BLOCK.getKey(state.getBlock()) + "\t" + props;
                if (id != rows.size() || !key.equals(line))
                    throw new IllegalStateException("번호 불일치 " + id);
                rows.add(row(id, state, probe, falling));
            }
            if (ids.readLine() != null) throw new IllegalStateException("상태 수 불일치");
        }
        try (BufferedWriter out = Files.newBufferedWriter(Path.of(args[0]))) {
            for (var entry : shapes.entrySet()) out.write("S\t" + entry.getValue() + "\t" + entry.getKey() + "\n");
            for (String row : rows) out.write(row + "\n");
        }
        System.out.printf("블록 상태 %,d개, 충돌 모양 %,d개%n", rows.size(), shapes.size());
        System.exit(0);
    }
}
