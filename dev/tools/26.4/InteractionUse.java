import java.io.*;
import java.lang.reflect.Field;
import java.lang.reflect.Method;
import java.nio.file.*;
import java.util.*;
import java.util.function.Predicate;
import com.mojang.authlib.GameProfile;
import io.netty.buffer.Unpooled;
import net.minecraft.SharedConstants;
import net.minecraft.client.*;
import net.minecraft.client.gui.Gui;
import net.minecraft.client.multiplayer.*;
import net.minecraft.client.multiplayer.prediction.BlockStatePredictionHandler;
import net.minecraft.client.player.LocalPlayer;
import net.minecraft.client.resources.sounds.SoundInstance;
import net.minecraft.client.sounds.*;
import net.minecraft.client.tutorial.Tutorial;
import net.minecraft.core.*;
import net.minecraft.core.component.*;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.data.registries.VanillaRegistries;
import net.minecraft.network.*;
import net.minecraft.network.codec.StreamCodec;
import net.minecraft.network.protocol.Packet;
import net.minecraft.network.protocol.game.*;
import net.minecraft.server.Bootstrap;
import net.minecraft.server.packs.PackType;
import net.minecraft.server.packs.repository.ServerPacksSource;
import net.minecraft.server.packs.resources.MultiPackResourceManager;
import net.minecraft.sounds.*;
import net.minecraft.tags.TagLoader;
import net.minecraft.util.HashOps;
import net.minecraft.util.RandomSource;
import net.minecraft.world.*;
import net.minecraft.world.attribute.EnvironmentAttributeSystem;
import net.minecraft.world.damagesource.DamageSources;
import net.minecraft.world.effect.*;
import net.minecraft.world.entity.*;
import net.minecraft.world.entity.ai.attributes.Attributes;
import net.minecraft.world.entity.player.Input;
import net.minecraft.world.flag.*;
import net.minecraft.world.inventory.*;
import net.minecraft.world.item.*;
import net.minecraft.world.item.Items;
import net.minecraft.world.item.context.BlockPlaceContext;
import net.minecraft.world.item.crafting.*;
import net.minecraft.world.level.*;
import net.minecraft.world.level.block.*;
import net.minecraft.world.level.block.Blocks;
import net.minecraft.world.level.block.entity.BlockEntity;
import net.minecraft.world.level.block.state.BlockState;
import net.minecraft.world.level.border.WorldBorder;
import net.minecraft.world.level.material.FluidState;
import net.minecraft.world.phys.*;
import net.minecraft.world.phys.shapes.*;

import net.minecraft.world.level.block.entity.*;
import net.minecraft.world.entity.animal.Animal;
import net.minecraft.world.item.context.UseOnContext;
import net.minecraft.world.level.block.state.BlockBehaviour;
import net.minecraft.world.level.block.state.properties.BlockStateProperties;
import net.minecraft.nbt.NbtOps;
import net.minecraft.world.level.chunk.*;
import net.minecraft.world.level.material.Fluids;

// dev/tools/oracle.sh InteractionUse build/uses [tables | shapes]
@SuppressWarnings("deprecation")
public class InteractionUse extends Interaction {
    static int bit(boolean b) { return b?1:0; }
    static String name(Object o) {
        var c=o.getClass();
        while(c.getSimpleName().isEmpty()) c=c.getSuperclass();
        return OldNames.type(c.getSimpleName());
    }
    static Entity create(EntityType<?> t) {
        return t==EntityTypes.PLAYER ? new Player(2) : t.create(world,new EntitySpawnRequest(EntitySpawnReason.LOAD,true));
    }
    static String slots(Entity e) {
        return e instanceof LivingEntity l ? "\t"+bit(l.canUseSlot(EquipmentSlot.BODY))+"\t"+bit(l.canUseSlot(EquipmentSlot.SADDLE)) : "\t0\t0";
    }
    static void tables() throws Exception {
        var out=new StringBuilder();
        var items=new StringBuilder();
        var mobs=new StringBuilder();
        for(var t:BuiltInRegistries.ENTITY_TYPE) {
            Entity e=create(t);
            items.append("E\t"+BuiltInRegistries.ENTITY_TYPE.getId(t)+"\t"+bit(t.isAllowedInPeaceful())+"\n");
            mobs.append(BuiltInRegistries.ENTITY_TYPE.getId(t)+"\t"+(e instanceof LivingEntity l?l.getMaxHealth():0)+"\t"+bit(t.canSerialize())+"\t"+bit(e instanceof Animal)+slots(e));
            if(e instanceof Mob m) m.setBaby(true);
            mobs.append(slots(e)+"\n");
        }
        for(var b:BuiltInRegistries.BLOCK) {
            int id=BuiltInRegistries.BLOCK.getId(b);
            out.append("B\t"+id+"\t"+name(b)+"\t"+(b instanceof FlowerPotBlock p ? BuiltInRegistries.ITEM.getId(p.getPotted().asItem()) : b instanceof EntityBlock eb && eb.newBlockEntity(at,b.defaultBlockState()) instanceof Container c ? c.getContainerSize() : 0)+"\n");
        }
        for(var i:BuiltInRegistries.ITEM) {
            int id=BuiltInRegistries.ITEM.getId(i);
            out.append("I\t"+id+"\t"+name(i)+"\t"+bit(i instanceof SignApplicator)+"\n");
            var f=SuspiciousEffectHolder.tryGet(i);
            if(f!=null) mobs.append("F\t"+id+"\t"+DataComponents.SUSPICIOUS_STEW_EFFECTS.codecOrThrow().encodeStart(lookup.createSerializationContext(NbtOps.INSTANCE), f.getSuspiciousEffects()).getOrThrow()+"\n");
            var stack=new ItemStack(i,2);
            player.setItemInHand(main,stack);
            int code=0;
            if(!stack.isEmpty() && i.getClass().getMethod("use",Level.class,net.minecraft.world.entity.player.Player.class,InteractionHand.class).getDeclaringClass()!=Item.class)
                code=kind(stack.use(world,player,main));
            items.append("I\t"+id+"\t"+name(i)+"\t"+code+"\t"+bit(i.isEnabled(FeatureFlags.VANILLA_SET))+"\t"+(i instanceof BucketItem b?(b.getContent()==Fluids.WATER?1:b.getContent()==Fluids.LAVA?2:i instanceof MobBucketItem?3:0):0)+"\n");
            if(player.isUsingItem()) player.stopUsingItem();
            player.getCooldowns().removeCooldown(player.getCooldowns().getCooldownGroup(stack));
        }
        player.setItemInHand(main,ItemStack.EMPTY);
        var burn=FireBlock.class.getDeclaredMethod("canBurn", BlockState.class);
        burn.setAccessible(true);
        String lastLiquid="";
        for(var s:Block.BLOCK_STATE_REGISTRY) {
            world.blocks.put(at.asLong(),s);
            int flags=(s.isRedstoneConductor(world,at)?1:0)|(s.shouldRedstoneWireConnectTo(world,at,null)?2:0);
            for(Direction d:Direction.Plane.HORIZONTAL) if(s.shouldRedstoneWireConnectTo(world,at,d)) flags|=1<<d.get3DDataValue();
            if(s.hasAnalogOutputSignal()) flags|=(1+s.getAnalogOutputSignal(world,at,Direction.NORTH))<<6;
            if((boolean)burn.invoke(Blocks.FIRE,s)) flags|=2048;
            if(s.getBlock() instanceof BonemealableBlock b && b.isValidBonemealTarget(world,at,s,BonemealSource.INTERACTION)) flags|=4096;
            if(s.getBlock() instanceof GrowingPlantHeadBlock h && !h.isMaxAge(s)) flags|=8192;
            if(s.hasProperty(BlockStateProperties.LIT)&&!s.getValue(BlockStateProperties.LIT)) flags|=16384;
            if(!s.propagatesSkylightDown()) flags|=32768;
            int waterFlags=bit(s.canBeReplaced(Fluids.WATER)) | bit(s.canBeReplaced(Fluids.LAVA))<<1;
            if(s.is(Blocks.BARRIER)) waterFlags|=16;
            int fill=0,drain=0,received=0;
            if(s.getBlock() instanceof LiquidBlockContainer container) {
                waterFlags|=4;
                if(container.canPlaceLiquid(player,world,at,s,Fluids.WATER.getSource())) waterFlags|=8;
                container.placeLiquid(world,at,s,Fluids.WATER.getSource());
                if(world.getBlockState(at)!=s) fill=Block.getId(world.getBlockState(at));
            }
            if(s.getBlock() instanceof BucketPickup pickup) {
                world.blocks.put(at.asLong(),s);
                player.getAbilities().instabuild=true;
                mc.gameMode.setLocalMode(GameType.CREATIVE,null);
                received=BuiltInRegistries.ITEM.getId(pickup.pickupBlock(player,world,at,s).getItem());
                mc.gameMode.setLocalMode(GameType.SURVIVAL,null);
                if(received!=0 && s.hasProperty(BlockStateProperties.WATERLOGGED)) drain=Block.getId(s.setValue(BlockStateProperties.WATERLOGGED,false));
            }
            String liquid="\t"+waterFlags+"\t"+fill+"\t"+drain+"\t"+received+"\n";
            if(!liquid.equals(lastLiquid)) items.append("L\t"+Block.getId(s)+liquid);
            lastLiquid=liquid;
            world.blocks.clear();
            if(flags!=0) out.append("S\t"+Block.getId(s)+"\twire\t"+flags+"\n");
            HoneycombItem.getWaxed(s).ifPresent(w->items.append("W\t"+Block.getId(s)+"\t"+Block.getId(w)+"\n"));
        }
        Files.writeString(Path.of("data/interaction_blocks.tsv"),out);
        Files.writeString(Path.of("data/interaction_entities.tsv"),mobs);
        Files.writeString(Path.of("data/interaction_items.tsv"),items);
        PlacementData.write();
    }

    static class UseWorld extends World {
        boolean rain, daylight;
        @Override public boolean isRainingAt(BlockPos p) { return rain; }
        @Override public void addAlwaysVisibleParticle(net.minecraft.core.particles.ParticleOptions p,double x,double y,double z,double a,double b,double c) {}
        @Override public void addAlwaysVisibleParticle(net.minecraft.core.particles.ParticleOptions p,boolean force,double x,double y,double z,double a,double b,double c) {}
        int changes;
        long[] positions;
        int[] states;
        boolean shaping;
        @Override public boolean setBlock(BlockPos p,BlockState s,int flags,int limit) {
            var old=getBlockState(p);
            if(!super.setBlock(p,s,flags,limit)) return false;
            if(shaping && (flags&16)==0 && limit>0) {  // Level.setBlock 의 이웃 부분 그대로
                int f=flags&-34;
                old.updateIndirectNeighbourShapes(this,p,f,limit-1);
                s.updateNeighbourShapes(this,p,f,limit-1);
                s.updateIndirectNeighbourShapes(this,p,f,limit-1);
            }
            if(positions!=null) { positions[changes]=p.asLong(); states[changes++]=Block.getId(s); }
            return true;
        }
        BlockEntity be;
        LevelChunk scan;
        List<BlockPos> last;
        @Override public LevelChunk getChunk(int x,int z) {
            if (scan==null) { scan=new LevelChunk(this,ChunkPos.ZERO); last=new ArrayList<>(); }
            for(var p:last) scan.getSection(getSectionIndex(p.getY())).setBlockState(p.getX()&15,p.getY()&15,p.getZ()&15,Blocks.AIR.defaultBlockState());
            last.clear();
            blocks.forEach((pos,s)->{
                var p=BlockPos.of(pos);
                if((p.getX()>>4)==x && (p.getZ()>>4)==z) {
                    scan.getSection(getSectionIndex(p.getY())).setBlockState(p.getX()&15,p.getY()&15,p.getZ()&15,s);
                    last.add(p);
                }
            });
            return scan;
        }
        @Override public <T extends Entity> boolean hasEntities(net.minecraft.world.level.entity.EntityTypeTest<Entity,T> type,AABB area,Predicate<? super T> test) {
            return !getEntities(type,area,test).isEmpty();
        }
        @Override public BlockEntity getBlockEntity(BlockPos p) { return at.equals(p)?be:null; }
        @Override public int getRawBrightness(BlockPos p,int darken) { return daylight?Math.max(0,15-darken):0; }
        @Override public Entity getEntity(int id) { return player!=null && player.getId()==id ? player : target!=null && target.getId()==id ? target : null; }
        @Override public Entity getEntity(UUID id) { return player!=null && player.getUUID().equals(id)?player:null; }
        @Override public void sendBlockUpdated(BlockPos p,BlockState a,BlockState b,int flags) {}
        @Override public void setBlocksDirty(BlockPos p,BlockState a,BlockState b) {}
        @Override public void blockEntityChanged(BlockPos p) {}
        @Override public net.minecraft.resources.ResourceKey<Level> dimension() { return Level.OVERWORLD; }
    }
    record TargetCase(Entity entity, byte[] data) {}
    static Player stranger;
    static TargetCase targetCase(EntityType<?> t,int v) throws Exception {
        if(stranger==null) { stranger=new Player(3); stranger.setUUID(new UUID(0,43)); }
        var e=create(t);
        e.setId(2);
        e.setPos(8.5,4,7.5);
        e.setOnGround((v&1)!=0);
        boolean mine=v==2 || v==4, tame=mine || v==3;
        if(e instanceof Mob m) {
            m.setBaby(v==1 || v==4);
            if(m instanceof TamableAnimal a) { a.setTame(tame,false); if(tame) a.setOwner(mine?player:stranger); }
            if(m instanceof net.minecraft.world.entity.animal.equine.AbstractHorse h) h.setTamed(tame);
            if(m instanceof net.minecraft.world.entity.animal.equine.AbstractChestedHorse h) h.setChest(v==3);
            if(m instanceof net.minecraft.world.entity.animal.sheep.Sheep s) { s.setColor(DyeColor.values()[v]); s.setSheared(v==3); }
            if(v==2 || v==4) m.setHealth(Math.max(1,m.getMaxHealth()/2));
            if(v==2 || v==3) {
                if(t==EntityTypes.PIG || t==EntityTypes.STRIDER || m instanceof net.minecraft.world.entity.animal.equine.AbstractHorse || m instanceof net.minecraft.world.entity.animal.nautilus.AbstractNautilus) m.setItemSlot(EquipmentSlot.SADDLE,new ItemStack(Items.SADDLE));
                if(t==EntityTypes.COPPER_GOLEM || t==EntityTypes.ALLAY) m.setItemSlot(EquipmentSlot.MAINHAND,new ItemStack(Items.STICK));
                if(t==EntityTypes.PIGLIN) m.setItemSlot(EquipmentSlot.OFFHAND,new ItemStack(Items.GOLD_INGOT));
                if(t==EntityTypes.WOLF || t==EntityTypes.HAPPY_GHAST) m.setItemSlot(EquipmentSlot.BODY,new ItemStack(t==EntityTypes.WOLF?Items.WOLF_ARMOR:Items.HARNESS.pick(DyeColor.WHITE)));
            }
        }
        if(e instanceof net.minecraft.world.entity.decoration.ItemFrame f && v==2) f.setItem(new ItemStack(Items.STICK),false);
        boolean leash=e instanceof Leashable && v==5;
        if(leash) ((Leashable)e).setLeashedTo(player,false);
        var b=new RegistryFriendlyByteBuf(Unpooled.buffer(),access);
        try {
            b.writeByte(bit(leash) | bit(e.onGround())<<1);
            var md=e.getEntityData().getNonDefaultValues();
            ClientboundSetEntityDataPacket.STREAM_CODEC.encode(b,new ClientboundSetEntityDataPacket(e.getId(),md==null?List.of():md));
            var eq=new ArrayList<com.mojang.datafixers.util.Pair<EquipmentSlot,ItemStack>>();
            if(e instanceof LivingEntity l) for(var s:EquipmentSlot.VALUES) if(!l.getItemBySlot(s).isEmpty()) eq.add(com.mojang.datafixers.util.Pair.of(s,l.getItemBySlot(s)));
            if(!eq.isEmpty()) ClientboundSetEquipmentPacket.STREAM_CODEC.encode(b,new ClientboundSetEquipmentPacket(e.getId(),eq));
            e.getEntityData().packDirty();
            return new TargetCase(e,io.netty.buffer.ByteBufUtil.getBytes(b));
        } finally { b.release(); }
    }
    static int actions,swing,rows;
    static class Mode extends MultiPlayerGameMode {
        Mode() { super(mc,wire); }
        InteractionResult recordResult(InteractionResult r) { actions=actions*8+1+kind(r); return r; }
        @Override public InteractionResult useItemOn(LocalPlayer p, InteractionHand h, BlockHitResult hit) {
            return recordResult(super.useItemOn(p,h,hit));
        }
        @Override public InteractionResult useItem(net.minecraft.world.entity.player.Player p,InteractionHand h) {
            return recordResult(super.useItem(p,h));
        }
        @Override public InteractionResult interact(net.minecraft.world.entity.player.Player p,Entity e,EntityHitResult hit,InteractionHand h) {
            return recordResult(super.interact(p,e,hit,h));
        }
    }
    static class TestPlayer extends Player {
        TestPlayer() { super(1); }
        @Override public boolean isInWater() { return submerged; }
        @Override public boolean isTextFilteringEnabled() { return false; }
        @Override public boolean swing(InteractionHand h,net.minecraft.world.item.component.SwingAnimation a,boolean send) {
            swing=h.ordinal()+1;
            return super.swing(h,a,send);
        }
    }
    static final Random rng=new Random(263061);
    static Field cooldowns, endTime;
    static Method start;
    static RegistryFriendlyByteBuf buf;
    static OutputStream output;
    static UseWorld level;
    static Player obstacle;
    static final Map<Class<?>,StreamCodec<RegistryFriendlyByteBuf,Object>> codecs=new HashMap<>();
    static final Set<Integer> knownBE=new HashSet<>();
    static void flush() throws Exception { buf.readBytes(output,buf.readableBytes()); buf.clear(); }
    static void blockEntity(BlockState s,int v) throws Exception {
        level.be=null;
        if(!(s.getBlock() instanceof EntityBlock eb)) return;
        var b=level.be=eb.newBlockEntity(at,s);
        if(b==null) return;
        b.setLevel(world);
        boolean special=true;
        if(b instanceof SignBlockEntity sign) {
            if((v&1)!=0) sign.setWaxed(true);
        } else if(b instanceof DecoratedPotBlockEntity pot) {
            if(v!=0) pot.setTheItem(new ItemStack(v==1 ? Items.STICK : Items.COAL,v==3?64:3));
        } else if(b instanceof CampfireBlockEntity camp) {
            for(int i=0;i<(v==3?4:v);i++) camp.getItems().set(i,new ItemStack(Items.BEEF));
        } else if(b instanceof LecternBlockEntity lectern) {
            if(s.getValue(LecternBlock.HAS_BOOK)) lectern.setBook(new ItemStack(Items.WRITABLE_BOOK));
        } else if(b instanceof ChiseledBookShelfBlockEntity shelf) {
            for(int i=0;i<6;i++) if(s.getValue(ChiseledBookShelfBlock.SLOT_OCCUPIED_PROPERTIES.get(i))) shelf.setItem(i,new ItemStack(Items.BOOK));
        } else if(b instanceof JukeboxBlockEntity jukebox) {
            if(s.getValue(JukeboxBlock.HAS_RECORD)) jukebox.setTheItem(new ItemStack(Items.MUSIC_DISC_CAT));
        } else special=false;
        int key=Block.getId(s)*4+v;
        if(special && knownBE.add(key)) {
            buf.writeByte(6);
            buf.writeVarInt(key);
            buf.writeVarInt(BuiltInRegistries.BLOCK_ENTITY_TYPE.getId(b.getType()));
            buf.writeNbt(b.saveWithoutMetadata(access));
        }
    }
    @SuppressWarnings("unchecked")
    static void click(int group,BlockState s,Item item,Item off,int flags,int neighbour,int face,int xyz,int v) throws Exception {
        var inv=player.getInventory();
        var cooldown=(Map<net.minecraft.resources.Identifier,Object>)cooldowns.get(player.getCooldowns());
        cooldown.clear();
        if(player.isUsingItem()) player.stopUsingItem();
        player.sneak=(flags&4)!=0;
        mc.gameMode.setLocalMode(GameType.byId(flags&3),null);
        player.getFoodData().setFoodLevel((flags&8)==0?20:8);
        var hand=item==Items.AIR?ItemStack.EMPTY:new ItemStack(item,(flags&16)==0?1:3);
        var other=off==Items.AIR?ItemStack.EMPTY:new ItemStack(off);
        player.setItemInHand(main,hand);
        player.setItemInHand(InteractionHand.OFF_HAND,other);
        if((flags&32)!=0) player.getCooldowns().addCooldown(hand,12);
        level.getLevelData().setDifficulty((flags&128)==0?Difficulty.NORMAL:Difficulty.PEACEFUL);
        if((flags&64)!=0) {
            if(item==Items.NAME_TAG) hand.set(DataComponents.CUSTOM_NAME,net.minecraft.network.chat.Component.literal("Milo"));
            else if(item==Items.POTION) hand.set(DataComponents.POTION_CONTENTS,new net.minecraft.world.item.alchemy.PotionContents(net.minecraft.world.item.alchemy.Potions.WATER));
            else if(item==Items.TRIDENT) {
                hand.enchant(access.lookupOrThrow(net.minecraft.core.registries.Registries.ENCHANTMENT).getOrThrow(net.minecraft.world.item.enchantment.Enchantments.RIPTIDE),1);
                if(v==4) hand.setDamageValue(hand.getMaxDamage()-1);
            }
            else hand.set(DataComponents.CAN_PLACE_ON,new AdventureModePredicate(List.of(net.minecraft.advancements.predicates.BlockPredicate.Builder.block()
                    .of(BuiltInRegistries.BLOCK,Blocks.STONE).build())));
        }
        aim(0,group==4?35:group==9?30:0);
        int state=Block.getId(s);
        world.blocks.clear();
        if(group==10) {
            level.rain=v==1 || v==4;
            player.submerged=v==3;
            if(v==2) world.blocks.put(new BlockPos(8,6,5).asLong(),Blocks.STONE.defaultBlockState());
        }
        level.be=null;
        if(group==3 || group==8 || group==11) mc.hitResult=new EntityHitResult(world.target,new Vec3(8.5,4+(xyz&255)/128.,7.5));
        else {
            world.target=null;
            if(!s.isAir()) world.blocks.put(at.asLong(),s);
            var dir=Direction.from3DDataValue(face);
            var near=at.relative(dir);
            if(neighbour==1 || neighbour==2) world.blocks.put(near.asLong(),(neighbour==1?Blocks.STONE:Blocks.WATER).defaultBlockState());
            if(neighbour==3) { obstacle.setPos(near.getX()+.5,near.getY(),near.getZ()+.5); world.target=obstacle; }
            if(neighbour==4) world.blocks.put(at.below().asLong(),Blocks.STONE.defaultBlockState());
            if(group==4 || group==9) {
                world.blocks.put(new BlockPos(8,3,8).asLong(),s);
                mc.hitResult=BlockHitResult.miss(Vec3.ZERO,dir,at);
            } else {
                blockEntity(s,v);
                var loc=new Vec3(8+((xyz>>16)&255)/128.,5+((xyz>>8)&255)/128.,8+(xyz&255)/128.);
                mc.hitResult=new BlockHitResult(loc,dir,at,false);
            }
        }
        buf.writeByte(group);
        buf.writeShort(state);
        buf.writeShort(BuiltInRegistries.ITEM.getId(item));
        buf.writeShort(BuiltInRegistries.ITEM.getId(off));
        buf.writeByte(flags);
        buf.writeByte(neighbour);
        buf.writeByte(face);
        buf.writeMedium(xyz);
        buf.writeByte(v);
        if((flags&64)!=0) ItemStack.OPTIONAL_STREAM_CODEC.encode(buf,hand);
        wire.packets.clear();
        actions=swing=0;
        level.changes=0;
        world.getRandom().setSeed(rows);
        try { start.invoke(mc); } catch(Throwable ex) {
            throw new IllegalStateException("row "+rows+" "+s+" "+item+" off="+off+" flags="+flags+" target="+world.target,ex);
        }
        buf.writeShort(actions);
        buf.writeByte(swing);
        buf.writeByte(player.isUsingItem()?1+player.getUsedItemHand().ordinal():0);
        buf.writeVarInt(player.isUsingItem()?player.getUseItemRemainingTicks():0);
        for(int i=0;i<inv.getContainerSize();i++) {
            var stack=inv.getItem(i);
            if(!stack.isEmpty()) {
                buf.writeByte(i);
                ItemStack.OPTIONAL_STREAM_CODEC.encode(buf,stack);
            }
            if(i!=0 && i!=40 && !stack.isEmpty()) inv.setItem(i,ItemStack.EMPTY);
        }
        buf.writeByte(255);
        buf.writeByte(cooldown.size());
        for(var entry:cooldown.entrySet()) {
            buf.writeUtf(entry.getKey().toString());
            if(endTime==null) endTime=field(entry.getValue().getClass(),"endTime");
            buf.writeVarInt(endTime.getInt(entry.getValue()));
        }
        buf.writeByte(level.changes);
        for(int i=0;i<level.changes;i++) {
            buf.writeLong(level.positions[i]);
            buf.writeShort(level.states[i]);
        }
        buf.writeByte(wire.packets.size());
        for(var p:wire.packets) {
            var codec=codecs.get(p.getClass());
            if(codec==null) {
                codec=(StreamCodec<RegistryFriendlyByteBuf,Object>)p.getClass().getField("STREAM_CODEC").get(null);
                codecs.put(p.getClass(),codec);
            }
            int a=buf.writerIndex();
            buf.writeShort(0);
            buf.writeVarInt(ids.get(p.type()));
            codec.encode(buf,p);
            buf.setShort(a,buf.writerIndex()-a-2);
        }
        rows++;
        if(buf.writerIndex()>524288) flush();
    }
    static void generate(Path dir) throws Exception {
        Menus.loadRecipes();
        level=(UseWorld)world;
        level.positions=new long[256];
        level.states=new int[256];
        mc.gameMode=new Mode();
        mc.player=player=new TestPlayer();
        player.setPos(8.5,4,5.5);
        player.setOnGround(true);
        obstacle=new Player(2);
        start=method(Minecraft.class,"startUseItem");
        cooldowns=field(ItemCooldowns.class,"cooldowns");
        Files.createDirectories(dir);
        try(var w=new PrintWriter(Files.newBufferedWriter(dir.resolve("context.tsv")))) {
            log=w;
            var painting=access.lookupOrThrow(net.minecraft.core.registries.Registries.PAINTING_VARIANT);
            var b=new FriendlyByteBuf(Unpooled.buffer());
            try {
                b.writeUtf("minecraft:painting_variant");
                b.writeVarInt(painting.size());
                for(var p:painting) {
                    b.writeUtf(painting.getKey(p).toString());
                    b.writeBoolean(true);
                    b.writeNbt(net.minecraft.world.entity.decoration.painting.PaintingVariant.DIRECT_CODEC.encodeStart(access.createSerializationContext(NbtOps.INSTANCE),p).getOrThrow());
                }
                w.print("D "+io.netty.buffer.ByteBufUtil.hexDump(b)+"\n");
                b.clear();
                var enchantments=access.lookupOrThrow(net.minecraft.core.registries.Registries.ENCHANTMENT);
                b.writeUtf("minecraft:enchantment");
                b.writeVarInt(enchantments.size());
                for(var e:enchantments) {
                    b.writeUtf(enchantments.getKey(e).toString());
                    b.writeBoolean(true);
                    b.writeNbt(net.minecraft.world.item.enchantment.Enchantment.DIRECT_CODEC.encodeStart(lookup.createSerializationContext(NbtOps.INSTANCE),e).getOrThrow());
                }
                w.print("D "+io.netty.buffer.ByteBufUtil.hexDump(b)+"\n");
            } finally { b.release(); }
            tags(painting);
            tags(BuiltInRegistries.BLOCK);
            tags(BuiltInRegistries.ITEM);
            tags(BuiltInRegistries.ENTITY_TYPE);
            tags(BuiltInRegistries.FLUID);
            transformers();
            w.print("V "+HexFormat.of().formatHex(encode(Menus.sync))+"\n");
            if(w.checkError()) throw new IOException("context.tsv");
        }
        buf=new RegistryFriendlyByteBuf(Unpooled.buffer(1048576),access);
        try(var file=Files.newOutputStream(dir.resolve("use.bin"))) {
            output=file;
            var items=BuiltInRegistries.ITEM;
            var states=Block.BLOCK_STATE_REGISTRY;
            int n=0;
            for(var b:BuiltInRegistries.BLOCK) {
                var s=b.defaultBlockState();
                for(Item item:items) {
                    click(1,s,item,Items.AIR,0,0,1,0x408040,0);
                }
                if(++n%250==0) System.out.println("blocks "+n+" rows "+rows);
            }
            for(var b:List.of(Blocks.BELL,Blocks.OAK_SIGN,Blocks.WATER_CAULDRON,Blocks.LECTERN,Blocks.CHISELED_BOOKSHELF,Blocks.DECORATED_POT,
                    Blocks.CAMPFIRE,Blocks.JUKEBOX,Blocks.BEEHIVE,Blocks.STONE,Blocks.OBSIDIAN,Blocks.SPAWNER)) {
                var s=b.defaultBlockState();
                if(b==Blocks.BEEHIVE) s=s.setValue(BeehiveBlock.HONEY_LEVEL,5);
                if(b==Blocks.WATER_CAULDRON) s=s.setValue(LayeredCauldronBlock.LEVEL,3);
                for(Item item:List.of(Items.AIR,Items.STICK,Items.BOOK,Items.WRITTEN_BOOK,Items.BUCKET,Items.GLASS_BOTTLE,Items.PAINTING,Items.ITEM_FRAME,
                        Items.ARMOR_STAND,Items.END_CRYSTAL,Items.BEEF,Items.HONEYCOMB,Items.SHEARS)) for(int v=0;v<4;v++)
                    for(int f=0;f<6;f++) click(5,s,item,Items.STICK,0,0,f,0x404040,v);
            }
            for(int i=0;i<200000;i++) {
                int face=rng.nextInt(6), shift=face<2?8:face<4?0:16;
                int pos=(rng.nextInt(129)<<16)|(rng.nextInt(129)<<8)|rng.nextInt(129);
                pos=(pos&~(255<<shift))|((face&1)<<(shift+7));
                var s=states.byId(rng.nextInt(states.size()));
                Item item=items.byId(rng.nextInt(items.size())), off=items.byId(rng.nextInt(items.size()));
                if(rng.nextInt(5)==0) item=Items.AIR;
                int flags=rng.nextInt(32);
                if(item!=Items.AIR && rng.nextInt(20)==0) flags|=32;
                click(2,s,item,off,flags,rng.nextInt(5),face,pos,rng.nextInt(4));
            }
            for(var t:BuiltInRegistries.ENTITY_TYPE) {
                var choices=new TargetCase[6];
                buf.writeByte(7);
                buf.writeShort(BuiltInRegistries.ENTITY_TYPE.getId(t));
                for(int v=0;v<6;v++) {
                    var data=(choices[v]=targetCase(t,v)).data;
                    buf.writeVarInt(data.length);
                    buf.writeBytes(data);
                }
                for(Item item:items) {
                    int v=rng.nextInt(6);
                    var e=world.target=choices[v].entity;
                    click(3,Blocks.AIR.defaultBlockState(),item,Items.AIR,rng.nextInt(8)*4,0,0,rng.nextInt(256),v);
                    if(e.isRemoved() || e.getEntityData().isDirty() || (actions&7)>1 || item==Items.SHEARS || item==Items.GOLDEN_DANDELION)
                        choices[v]=targetCase(t,v);
                }
                // 먹이, 장비, 이름표는 무작위로 하나를 고르는 대신 여섯 메타데이터 조합을 모두 검사한다.
                for(int v=0;v<6;v++) for(var item:List.of(Items.AIR,Items.NAME_TAG,Items.SADDLE,Items.CHEST,Items.LEAD,Items.SHEARS,
                        Items.CARROT,Items.WHEAT,Items.BONE,Items.COD,Items.BEEF,Items.SALMON,Items.DYE.pick(DyeColor.RED),Items.BUCKET,Items.WATER_BUCKET,
                        Items.BOWL,Items.BRUSH,Items.GOLDEN_DANDELION,Items.GOLDEN_APPLE,Items.GOLD_INGOT,Items.IRON_INGOT,Items.WOLF_ARMOR,Items.STICK)) {
                    var e=world.target=choices[v].entity;
                    click(8,Blocks.AIR.defaultBlockState(),item,Items.STICK,item==Items.NAME_TAG?64:0,0,0,64,v);
                    if(e.isRemoved() || e.getEntityData().isDirty() || (actions&7)>1 || item==Items.SHEARS || item==Items.GOLDEN_DANDELION)
                        choices[v]=targetCase(t,v);
                }
                if(t==EntityTypes.TADPOLE) for(boolean lock:List.of(false,true)) {
                    world.target=targetCase(t,0).entity;
                    var sequence=lock?List.of(Items.SLIME_BALL,Items.GOLDEN_DANDELION,Items.WATER_BUCKET)
                                     :List.of(Items.SLIME_BALL,Items.SLIME_BALL,Items.WATER_BUCKET);
                    for(int i=0;i<sequence.size();i++) click(11,Blocks.AIR.defaultBlockState(),sequence.get(i),Items.AIR,0,i,0,64,0);
                }
            }
            for(var b:List.of(Blocks.STONE,Blocks.WATER,Blocks.LAVA,Blocks.END_PORTAL_FRAME))
                for(Item item:items) click(4,b.defaultBlockState(),item,Items.STICK,0,0,1,0,0);
            for(var b:List.of(Blocks.STONE,Blocks.WATER,Blocks.LAVA,Blocks.END_PORTAL_FRAME))
                for(Item item:items) click(9,b.defaultBlockState(),item,Items.STICK,0,0,1,0,0);
            for(var b:List.of(Blocks.STONE,Blocks.DIRT,Blocks.OBSIDIAN,Blocks.WATER_CAULDRON,Blocks.SPAWNER))
                for(Item item:items) {
                    if(item==Items.AIR) continue;
                    if(item instanceof SpawnEggItem) click(5,b.defaultBlockState(),item,Items.AIR,128,0,1,0x408040,0);
                    if(item==Items.POTION || item instanceof BlockItem || item instanceof BucketItem || item instanceof HangingEntityItem)
                        click(5,b.defaultBlockState(),item,Items.STICK,item==Items.POTION?64:66,0,1,0x408040,0);
                }
            level.daylight=true;
            for(Item plant:List.of(Items.BROWN_MUSHROOM,Items.RED_MUSHROOM))
                click(12,Blocks.STONE.defaultBlockState(),plant,Items.AIR,0,0,1,0x408040,0);
            for(Item crop:List.of(Items.WHEAT_SEEDS,Items.CARROT,Items.POTATO,Items.TORCHFLOWER_SEEDS,Items.PITCHER_POD,Items.BEETROOT_SEEDS))
                click(12,Blocks.FARMLAND.defaultBlockState(),crop,Items.AIR,0,0,1,0x408040,0);
            click(12,Blocks.PITCHER_CROP.defaultBlockState(),Items.BONE_MEAL,Items.AIR,0,0,1,0x408040,0);
            // 급류의 마른 땅, 비, 지붕 아래, 물속, 마지막 내구도
            for(int v=0;v<5;v++) click(10,Blocks.STONE.defaultBlockState(),Items.TRIDENT,Items.STICK,64,0,1,0x408040,v);
            buf.writeByte(0);
            buf.writeInt(rows);
            flush();
            System.out.println("use rows "+rows);
        } finally { buf.release(); }
    }
    // 옆 칸의 모양: 4x5x4 칸을 아무렇게나 채우고 한 칸을 바꾼 다음, 진짜 updateShape 들이 만든 결과를 적는다
    static final String[] FAMILIES={
        "redstone_wire redstone_wire redstone_wire repeater comparator stone glass hopper oak_trapdoor oak_stairs oak_slab redstone_block observer lever",
        "vine vine stone glass oak_leaves oak_slab oak_stairs", "glow_lichen sculk_vein resin_clump stone glass oak_slab oak_fence snow",
        "pale_moss_carpet pale_moss_carpet stone glass oak_slab", "kelp kelp_plant water stone magma_block", "cave_vines cave_vines_plant stone glass",
        "weeping_vines weeping_vines_plant stone glass", "twisting_vines twisting_vines_plant stone glass", "pointed_dripstone pointed_dripstone stone water",
        "sulfur_spike pointed_dripstone stone water", "big_dripleaf big_dripleaf_stem clay stone", "oak_door iron_door copper_door stone", "red_bed white_bed stone",
        "bamboo bamboo_sapling dirt stone", "bell bell stone oak_fence oak_slab", "campfire soul_campfire hay_block stone", "chorus_plant chorus_plant chorus_flower end_stone stone",
        "red_concrete_powder white_concrete_powder water oak_slab stone ladder", "fire fire soul_fire soul_sand netherrack oak_planks stone oak_leaves tnt",
        "pale_hanging_moss pale_oak_leaves stone", "red_mushroom_block brown_mushroom_block mushroom_stem stone",
        "note_block note_block skeleton_skull zombie_head stone sand gold_block glass oak_planks", "potent_sulfur potent_sulfur water water magma_block lava stone",
        "tripwire tripwire tripwire_hook stone", "attached_melon_stem attached_pumpkin_stem melon pumpkin melon_stem farmland", "cobblestone_wall brick_wall stone oak_fence oak_fence_gate glass_pane oak_slab",
        "oak_fence nether_brick_fence birch_fence_gate iron_bars red_stained_glass_pane stone oak_leaves", "oak_stairs brick_stairs stone",
        "chest trapped_chest chest", "copper_chest exposed_copper_chest waxed_copper_chest oxidized_copper_chest", "grass_block mycelium podzol snow snow_block powder_snow",
        "scaffolding stone", "tall_grass lilac pitcher_crop small_dripleaf tall_seagrass dirt farmland clay water", "sugar_cane cactus sand water", "rail powered_rail stone",
        "lantern chain torch wall_torch oak_sign oak_wall_sign ladder cocoa stone jungle_log", "piston piston_head sticky_piston stone", "" };
    static void neighbourShapes(Path file) throws Exception {
        level=(UseWorld)world;
        level.shaping=true;
        set(Level.class,world,"neighborUpdater",new net.minecraft.world.level.redstone.CollectingNeighborUpdater(world,1000000));
        var all=BuiltInRegistries.BLOCK.stream().toList();
        var seen=new HashSet<Block>();
        int total=0;
        try(var out=new DataOutputStream(new BufferedOutputStream(Files.newOutputStream(file)))) {
            for(var family:FAMILIES) {
                var blocks=new ArrayList<Block>();
                for(var id:family.split(" ")) if(!id.isEmpty()) BuiltInRegistries.BLOCK.getOptional(net.minecraft.resources.Identifier.withDefaultNamespace(id)).ifPresentOrElse(blocks::add,()->System.out.println("없는 블록 "+id));
                if(blocks.isEmpty()) blocks.addAll(all);
                for(int round=0, n=family.isEmpty()?40000:4000;round<n;round++) {
                    int empty=10+rng.nextInt(60);
                    java.util.function.Supplier<BlockState> pick=()->{
                        if(rng.nextInt(100)<empty) return Blocks.AIR.defaultBlockState();
                        var states=blocks.get(rng.nextInt(blocks.size())).getStateDefinition().getPossibleStates();
                        var s=states.get(rng.nextInt(states.size()));
                        return s.isAir()?Blocks.AIR.defaultBlockState():s;  // 가짜 월드에는 공기가 한 가지뿐이다
                    };
                    world.blocks.clear();
                    var before=new BlockState[80];
                    out.writeByte(1);
                    for(int i=0;i<80;i++) {
                        var s=before[i]=pick.get();
                        if(!s.isAir()) world.blocks.put(cell(i).asLong(),s);
                        out.writeShort(Block.getId(s));
                    }
                    int at=rng.nextInt(80);
                    var next=rng.nextInt(3)==0?Blocks.AIR.defaultBlockState():pick.get();
                    out.writeByte(at);
                    out.writeShort(Block.getId(next));
                    world.setBlock(cell(at),next,11);
                    var changes=new ArrayList<Integer>();
                    for(int i=0;i<80;i++) {
                        var s=world.getBlockState(cell(i));
                        if(s==(i==at?next:before[i])) continue;
                        // 줄기가 머리로 바뀔 때의 나이는 무작위다
                        if(s.getBlock() instanceof GrowingPlantHeadBlock && !before[i].is(s.getBlock())) s=s.setValue(GrowingPlantHeadBlock.AGE,0);
                        changes.add(i); changes.add(Block.getId(s));
                        seen.add(before[i].getBlock());
                    }
                    out.writeByte(changes.size()/2);
                    for(int i=0;i<changes.size();i+=2) { out.writeByte(changes.get(i)); out.writeShort(changes.get(i+1)); }
                    total++;
                }
            }
            out.writeByte(0);
        }
        System.out.println("shapes "+total+", 모양이 바뀐 블록 "+seen.size()+"종: "+seen.stream().map(InteractionUse::name).distinct().sorted().toList());
    }
    static BlockPos cell(int i) { return new BlockPos(4+i%4,4+i/16,4+i/4%4); }
    static int kind(InteractionResult result) {
        return result instanceof InteractionResult.Success s && s.swingSource()==InteractionResult.SwingSource.SERVER_ONLY ? 4 : outcome(result);
    }
    public static void main(String[] args) {
        try {
            setup(UseWorld.class);
            List<Registry<?>> regs = new ArrayList<>();
            access.registries().forEach(r -> regs.add(r.value()));
            for (var r : lookup.listRegistries().toList()) if(access.lookup(r.key()).isEmpty() && r.key().identifier().getPath().matches(".*(variant|archetype)|damage_type|block_sound_set|instrument|block_transformer|enchantment|dimension_type|trim_pattern|trim_material|worldgen/biome|jukebox_song")) regs.add(variantRegistry(r));
            access = new RegistryAccess.ImmutableRegistryAccess(regs).freeze();
            set(Level.class,world,"registryAccess",access);
            var packs=ServerPacksSource.createVanillaTrustedRepository();
            packs.reload();
            packs.setSelected(List.of("vanilla"));
            try(var resources=new MultiPackResourceManager(PackType.SERVER_DATA,packs.openAllSelected())) {
                var painting=access.lookupOrThrow(net.minecraft.core.registries.Registries.PAINTING_VARIANT);
                TagLoader.loadTagsForExistingRegistries(resources,new RegistryAccess.ImmutableRegistryAccess(List.of(painting))).forEach(t->t.apply());
            }
            set(Level.class,world,"palettedContainerFactory",PalettedContainerFactory.create(access));
            var mode=args.length>1?args[1]:"all";
            if(mode.equals("shapes")) { neighbourShapes(Path.of(args[0],"shapes.bin")); System.exit(0); }
            if(mode.equals("tables") || mode.equals("all")) tables();
            if(!mode.equals("tables")) generate(Path.of(args.length==0?"build/uses":args[0]));
            System.exit(0);
        } catch(Throwable ex) { ex.printStackTrace(); System.exit(1); }
    }
}

@SuppressWarnings("deprecation")
class PlacementData {
    static void write() throws Exception {
        var out = new StringBuilder();
        var reg = BuiltInRegistries.BLOCK;
        for (var item : BuiltInRegistries.ITEM) if (item instanceof BlockItem bi) {
            var all = new LinkedHashMap<Block,Item>();
            bi.registerBlocks(all,item);
            int wall = -1;
            for (var b : all.keySet()) if (b != bi.getBlock()) wall = reg.getId(b);
            out.append("I\t"+BuiltInRegistries.ITEM.getId(item)+"\t"+reg.getId(bi.getBlock())+"\t"+wall+"\t"+InteractionUse.name(item)+"\n");
        }
        for (var b : reg) {
            out.append("B\t"+reg.getId(b)+"\t"+BuiltInRegistries.ITEM.getId(b.asItem())+"\t");
            for (Class<?> c=b.getClass(); c!=Block.class; c=c.getSuperclass()) out.append(c.getSimpleName()+",");
            out.append("Block\n");
            if (b instanceof EntityBlock eb && eb.newBlockEntity(BlockPos.ZERO,b.defaultBlockState()) instanceof Container c) out.append("C\t"+reg.getId(b)+"\t"+c.getContainerSize()+"\n");
        }
        var w = net.minecraft.world.level.EmptyBlockGetter.INSTANCE;
        var p = net.minecraft.core.BlockPos.ZERO;
        String prev = "";
        var post = Block.column(2.0,0.0,16.0);
        var arms = Shapes.rotateHorizontal(Block.boxZ(2.0,16.0,0.0,9.0));
        for (var s : Block.BLOCK_STATE_REGISTRY) {
            int mask = s.isFaceSturdy(w,p,Direction.UP,SupportType.RIGID) ? 64 : 0;
            if (s.isRedstoneConductor(w,p)) mask |= 128;
            if (s.liquid()) mask |= 256;
            if (Block.isExceptionForConnection(s)) mask |= 512;
            if (!s.getCollisionShape(w,p).getFaceShape(Direction.UP).isEmpty()) mask |= 1024;
            var below=s.getCollisionShape(w,p).getFaceShape(Direction.DOWN);
            if(!Shapes.joinIsNotEmpty(post,below,BooleanOp.ONLY_FIRST)) mask |= 1<<24;
            for (Direction d: Direction.Plane.HORIZONTAL)
                if (!Shapes.joinIsNotEmpty(arms.get(d),below,BooleanOp.ONLY_FIRST)) mask |= 1<<(24+d.get3DDataValue());
            int signals = 0;
            for (Direction d : Direction.values()) {
                int bit = 1 << d.get3DDataValue();
                if (s.isFaceSturdy(w,p,d,SupportType.CENTER)) mask |= bit;
                if (MultifaceBlock.canAttachTo(w,d.getOpposite(),p,s)) mask |= bit<<12;
                if (Block.isFaceFull(s.getCollisionShape(w,p),d)) mask |= bit<<18;
                if (s.getSignal(w,p,d)>0) signals |= bit;
                if (s.getDirectSignal(w,p,d)>0) signals |= bit<<6;
                if (s.shouldRedstoneWireConnectTo(w,p,d)) signals |= bit<<12;
            }
            var note = s.instrument();
            int instrument = Block.getId(Blocks.NOTE_BLOCK.defaultBlockState().setValue(NoteBlock.INSTRUMENT,note));
            String row = "\t"+mask+"\t"+signals+"\t"+(note.worksAboveNoteBlock() ? -instrument : instrument)+"\n";
            if (!prev.equals(row)) out.append("S\t"+Block.getId(s)+row);
            prev = row;
        }
        Files.writeString(Path.of("data/interaction_place.tsv"),out);
    }
}
