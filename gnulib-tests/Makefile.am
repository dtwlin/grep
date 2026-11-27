AM_CFLAGS = $(GNULIB_TEST_WARN_CFLAGS) $(WERROR_CFLAGS)

include gnulib.mk

# test-free.c copies pages surrounding a malloc'd block via ptr_aligned
# to test munmap() failure on VMA exhaustion.  GCC's _FORTIFY_SOURCE=3
# dynamic object-size checks flag that deliberate out-of-bounds memcpy.
test_free_CPPFLAGS = $(AM_CPPFLAGS) -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=0
