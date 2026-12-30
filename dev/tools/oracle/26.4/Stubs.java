import java.lang.classfile.ClassFile;
import java.lang.constant.ClassDesc;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import sun.misc.Unsafe;

/**
 * 라이브러리는 26.3 의 것을 빌려 쓴다(oracle.sh). 26.4 의 Minecraft 는 authlib 13 에만 있는 클래스 셋을 필드와 메서드의 형으로 적어 두어, 칸을 이름으로 찾기만 해도 죽는다.
 * 부르지는 않으므로 빈 클래스로 자리만 채운다. 26.4 의 authlib 가 있으면 아무것도 하지 않는다.
 */
@SuppressWarnings("removal")
public class Stubs {
    static void fill() throws Exception {
        ClassLoader game = ClassLoader.getSystemClassLoader();
        for (String name : new String[]{"com.mojang.authlib.services.signaling.MinecraftServicesSignalingService", "com.mojang.authlib.services.response.FriendUpdate", "com.mojang.authlib.services.response.FriendUpdateType"}) {
            try {
                Class.forName(name, false, game);
            } catch (ClassNotFoundException missing) {
                var the = Unsafe.class.getDeclaredField("theUnsafe");
                the.setAccessible(true);
                var unsafe = (Unsafe)the.get(null);
                var trusted = MethodHandles.Lookup.class.getDeclaredField("IMPL_LOOKUP");
                var lookup = (MethodHandles.Lookup)unsafe.getObject(unsafe.staticFieldBase(trusted), unsafe.staticFieldOffset(trusted));
                byte[] empty = ClassFile.of().build(ClassDesc.of(name), c -> c.withFlags(ClassFile.ACC_PUBLIC));
                try {
                    lookup.findVirtual(ClassLoader.class, "defineClass", MethodType.methodType(Class.class, String.class, byte[].class, int.class, int.class)).invoke(game, name, empty, 0, empty.length);
                } catch (Throwable e) { throw new IllegalStateException(name, e); }
            }
        }
    }
}
