// dev/tools/oracle.sh BucketSounds data/bucket_sounds.tsv
import java.nio.file.Files;
import java.nio.file.Path;
import net.minecraft.SharedConstants;
import net.minecraft.core.registries.BuiltInRegistries;
import net.minecraft.server.Bootstrap;
import net.minecraft.sounds.SoundEvent;
import net.minecraft.world.item.MobBucketItem;
import net.minecraft.world.level.block.BucketPickup;

public class BucketSounds {
    public static void main(String[] args) throws Exception {
        SharedConstants.tryDetectVersion();
        Bootstrap.bootStrap();
        var out = new StringBuilder();
        var empty = MobBucketItem.class.getDeclaredField("emptySound");
        empty.setAccessible(true);
        var sounds = BuiltInRegistries.SOUND_EVENT;
        for (var item : BuiltInRegistries.ITEM) if (item instanceof MobBucketItem)
            out.append("I\t").append(BuiltInRegistries.ITEM.getId(item)).append('\t')
                .append(sounds.getId((SoundEvent)empty.get(item))).append('\n');
        for (var block : BuiltInRegistries.BLOCK) if (block instanceof BucketPickup pickup)
            pickup.getPickupSound().ifPresent(sound -> out.append("B\t").append(BuiltInRegistries.BLOCK.getId(block))
                .append('\t').append(sounds.getId(sound)).append('\n'));
        Files.writeString(Path.of(args[0]), out);
    }
}
